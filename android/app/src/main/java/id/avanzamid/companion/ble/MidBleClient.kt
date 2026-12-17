package id.avanzamid.companion.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import id.avanzamid.companion.protocol.BleLineReassembler
import id.avanzamid.companion.protocol.LiveTelemetrySnapshot
import id.avanzamid.companion.protocol.MidAlertType
import id.avanzamid.companion.protocol.MidProtocol
import id.avanzamid.companion.state.BleConnectionStatus
import id.avanzamid.companion.state.DiscoveredBleDevice
import id.avanzamid.companion.state.MidStateStore
import id.avanzamid.companion.util.MidPermissions
import java.nio.charset.StandardCharsets
import java.text.SimpleDateFormat
import java.util.ArrayDeque
import java.util.Date
import java.util.Locale

/**
 * Pengelola BLE Client untuk AvanzaMID:
 * - Scan terfilter (tetap berjalan saat layar mati di Android 8.1+)
 * - Mendeteksi perangkat AvanzaMID yang sudah ter-bond lewat BLE HID OS
 * - Pairing/Bonding, negosiasi MTU 247, subscribe CCCD Notify TX, & Auto-Reconnect
 */
@SuppressLint("MissingPermission")
class MidBleClient(
    context: Context,
    private val onAlertReceived: (MidAlertType) -> Unit,
    private val onTelemetryReceived: (LiveTelemetrySnapshot) -> Unit,
    private val onConnectionStatusChanged: (BleConnectionStatus) -> Unit
) {
    private val appContext = context.applicationContext
    private val mainHandler = Handler(Looper.getMainLooper())
    private val prefs = appContext.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    private val bluetoothManager =
        appContext.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
    private val bluetoothAdapter: BluetoothAdapter?
        get() = bluetoothManager.adapter

    private val lineReassembler = BleLineReassembler()
    private val discoveredMap = LinkedHashMap<String, DiscoveredBleDevice>()
    private val txWriteQueue = ArrayDeque<ByteArray>()

    private var activeGatt: BluetoothGatt? = null
    private var rxCharacteristic: BluetoothGattCharacteristic? = null
    private var txCharacteristic: BluetoothGattCharacteristic? = null

    private var autoReconnectDesired = false
    private var isScanning = false
    private var writeInFlight = false
    private var currentMtu = 23
    private var reconnectAttempt = 0
    private var receiversRegistered = false
    private var cacheRefreshAttempted = false

    private val mtuFallbackRunnable = Runnable {
        activeGatt?.discoverServices()
    }

    private val scanTimeoutRunnable = Runnable {
        stopBleScan()
        if (autoReconnectDesired && activeGatt == null) {
            scheduleReconnect("AvanzaMID belum ditemukan, mengulang pencarian...")
        }
    }

    private val reconnectRunnable = Runnable {
        if (autoReconnectDesired && activeGatt == null) {
            attemptFindOrConnect()
        }
    }

    private val btStateReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context?, intent: Intent?) {
            when (intent?.action) {
                BluetoothAdapter.ACTION_STATE_CHANGED -> {
                    val state = intent.getIntExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.ERROR)
                    if (state == BluetoothAdapter.STATE_OFF || state == BluetoothAdapter.STATE_TURNING_OFF) {
                        stopBleScan()
                        closeGatt()
                        updateStatus(BleConnectionStatus.BLUETOOTH_OFF, "Nyalakan Bluetooth HP untuk terhubung.")
                    } else if (state == BluetoothAdapter.STATE_ON && autoReconnectDesired) {
                        reconnectAttempt = 0
                        attemptFindOrConnect()
                    }
                }

                BluetoothDevice.ACTION_BOND_STATE_CHANGED -> {
                    val dev: BluetoothDevice? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
                    } else {
                        @Suppress("DEPRECATION")
                        intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE)
                    }
                    if (dev != null) {
                        val bondStr = bondStateToLabel(dev.bondState)
                        MidStateStore.update { st ->
                            if (st.deviceAddress == dev.address) st.copy(bondStatus = bondStr) else st
                        }
                        refreshBondedDevicesList()
                    }
                }
            }
        }
    }

    fun start() {
        registerReceiversIfNeeded()
        autoReconnectDesired = true
        reconnectAttempt = 0
        val savedAddr = prefs.getString(KEY_SAVED_ADDRESS, null)
        MidStateStore.update { it.copy(savedAddress = savedAddr) }
        attemptFindOrConnect()
    }

    fun stop() {
        autoReconnectDesired = false
        mainHandler.removeCallbacksAndMessages(null)
        stopBleScan()
        closeGatt()
        unregisterReceiversIfNeeded()
        updateStatus(BleConnectionStatus.IDLE, "Koneksi BLE dihentikan.")
    }

    fun connectToAddress(address: String, initiateBondIfNeeded: Boolean = false) {
        if (!MidPermissions.hasBlePermissions(appContext)) {
            updateStatus(BleConnectionStatus.PERMISSION_MISSING, "Izin Bluetooth belum diberikan.")
            return
        }
        val adapter = bluetoothAdapter
        if (adapter == null || !adapter.isEnabled) {
            updateStatus(BleConnectionStatus.BLUETOOTH_OFF, "Bluetooth HP sedang mati.")
            return
        }

        autoReconnectDesired = true
        stopBleScan()
        val device = try {
            adapter.getRemoteDevice(address)
        } catch (_: IllegalArgumentException) {
            null
        } ?: return

        if (initiateBondIfNeeded && device.bondState == BluetoothDevice.BOND_NONE) {
            device.createBond()
        }
        connectGattInternal(device)
    }

    /**
     * Mengirim 1 frame protokol ke karakteristik RX ESP32 (mis. "TIME|12:00:00\n").
     * Dipakai oleh sinkronisasi jam, musik, dan GPS pada Tahap 8.
     */
    fun sendProtocolFrame(frameWithNewline: String): Boolean {
        val gatt = activeGatt ?: return false
        val rxChar = rxCharacteristic ?: return false
        if (MidStateStore.state.value.connectionStatus != BleConnectionStatus.CONNECTED) {
            return false
        }

        val payload = frameWithNewline.toByteArray(StandardCharsets.UTF_8)
        val maxChunk = (currentMtu - 3).coerceAtLeast(20)

        mainHandler.post {
            var offset = 0
            while (offset < payload.size) {
                val end = (offset + maxChunk).coerceAtMost(payload.size)
                txWriteQueue.addLast(payload.copyOfRange(offset, end))
                offset = end
            }
            drainWriteQueue(gatt, rxChar)
        }
        return true
    }

    private fun attemptFindOrConnect() {
        if (!MidPermissions.hasBlePermissions(appContext)) {
            updateStatus(BleConnectionStatus.PERMISSION_MISSING, "Berikan izin Bluetooth/Lokasi terlebih dahulu.")
            return
        }
        val adapter = bluetoothAdapter
        if (adapter == null || !adapter.isEnabled) {
            updateStatus(BleConnectionStatus.BLUETOOTH_OFF, "Bluetooth HP sedang nonaktif.")
            return
        }

        refreshBondedDevicesList()
        val savedAddr = prefs.getString(KEY_SAVED_ADDRESS, null)

        // 1. Cek apakah AvanzaMID sudah terkoneksi di level OS (mis. sebagai BLE HID Media Remote)
        val osConnected = bluetoothManager.getConnectedDevices(BluetoothProfile.GATT).firstOrNull { dev ->
            isTargetMidDevice(dev, savedAddr)
        }
        if (osConnected != null) {
            connectGattInternal(osConnected)
            return
        }

        // 2. Pada percobaan awal (atau selang-seling dengan scan), coba koneksi langsung ke perangkat AvanzaMID yang sudah ter-bond
        val bondedTarget = adapter.bondedDevices?.firstOrNull { dev ->
            isTargetMidDevice(dev, savedAddr)
        }
        if (bondedTarget != null && (reconnectAttempt % 2 == 0)) {
            connectGattInternal(bondedTarget)
            return
        }

        // 3. Jalankan BLE Scan dengan ScanFilter (tetap bekerja walau layar HP mati)
        startBleScan()
    }

    private fun isTargetMidDevice(device: BluetoothDevice, savedAddr: String?): Boolean {
        if (savedAddr != null && device.address.equals(savedAddr, ignoreCase = true)) {
            return true
        }
        val name = device.name ?: return false
        return name.equals(MidProtocol.DEVICE_NAME, ignoreCase = true)
    }

    private fun refreshBondedDevicesList() {
        if (!MidPermissions.hasBlePermissions(appContext)) return
        val bonded = bluetoothAdapter?.bondedDevices.orEmpty()
        for (dev in bonded) {
            val devName = dev.name ?: continue
            if (devName.contains("Avanza", ignoreCase = true) ||
                dev.address == prefs.getString(KEY_SAVED_ADDRESS, null)
            ) {
                discoveredMap[dev.address] = DiscoveredBleDevice(
                    name = devName,
                    address = dev.address,
                    rssi = 0,
                    bonded = true
                )
            }
        }
        MidStateStore.update { it.copy(discoveredDevices = discoveredMap.values.toList()) }
    }

    private fun startBleScan() {
        val scanner = bluetoothAdapter?.bluetoothLeScanner
        if (scanner == null) {
            scheduleReconnect("Scanner BLE belum siap...")
            return
        }
        if (isScanning) return

        // ScanFilter wajib disertakan agar Android 8.1+ mengizinkan scan saat layar HP mati
        val filters = listOf(
            ScanFilter.Builder().setServiceUuid(ParcelUuid(MidProtocol.SERVICE_UUID)).build(),
            ScanFilter.Builder().setDeviceName(MidProtocol.DEVICE_NAME).build()
        )
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()

        try {
            scanner.startScan(filters, settings, scanCallback)
            isScanning = true
            updateStatus(BleConnectionStatus.SCANNING, "Memindai perangkat BLE '${MidProtocol.DEVICE_NAME}'...")
            mainHandler.removeCallbacks(scanTimeoutRunnable)
            mainHandler.postDelayed(scanTimeoutRunnable, SCAN_WINDOW_MS)
        } catch (e: Exception) {
            isScanning = false
            scheduleReconnect("Gagal memulai scan BLE: ${e.message}")
        }
    }

    private fun stopBleScan() {
        mainHandler.removeCallbacks(scanTimeoutRunnable)
        if (!isScanning) return
        isScanning = false
        try {
            if (MidPermissions.hasBlePermissions(appContext) && bluetoothAdapter?.isEnabled == true) {
                bluetoothAdapter?.bluetoothLeScanner?.stopScan(scanCallback)
            }
        } catch (_: Exception) {
        }
    }

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val device = result.device ?: return
            // Utamakan nama live dari paket iklan BLE ("AvanzaMID") dibanding cache nama lama OS Android
            val advertisedName = result.scanRecord?.deviceName?.takeIf { it.isNotBlank() }
            val name = advertisedName ?: device.name ?: MidProtocol.DEVICE_NAME

            val item = DiscoveredBleDevice(
                name = name,
                address = device.address,
                rssi = result.rssi,
                bonded = (device.bondState == BluetoothDevice.BOND_BONDED)
            )
            discoveredMap[device.address] = item
            MidStateStore.update { it.copy(discoveredDevices = discoveredMap.values.toList()) }

            if (autoReconnectDesired && activeGatt == null) {
                stopBleScan()
                connectGattInternal(device)
            }
        }

        override fun onScanFailed(errorCode: Int) {
            isScanning = false
            scheduleReconnect("Scan BLE gagal (kode $errorCode), mencoba ulang...")
        }
    }

    private fun connectGattInternal(device: BluetoothDevice) {
        closeGatt()
        lineReassembler.reset()
        txWriteQueue.clear()
        writeInFlight = false
        currentMtu = 23
        cacheRefreshAttempted = false

        val devName = discoveredMap[device.address]?.name ?: device.name ?: MidProtocol.DEVICE_NAME
        MidStateStore.update {
            it.copy(
                deviceName = devName,
                deviceAddress = device.address,
                bondStatus = bondStateToLabel(device.bondState),
                negotiatedMtu = 23,
                txNotifyEnabled = false
            )
        }
        updateStatus(BleConnectionStatus.CONNECTING, "Menghubungkan ke $devName (${device.address})...")

        activeGatt = device.connectGatt(
            appContext,
            false,
            gattCallback,
            BluetoothDevice.TRANSPORT_LE
        )
    }

    private val gattCallback = object : BluetoothGattCallback() {

        override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int) {
            mainHandler.post {
                if (gatt !== activeGatt) {
                    try { gatt.close() } catch (_: Exception) {}
                    return@post
                }

                if (status == BluetoothGatt.GATT_SUCCESS && newState == BluetoothProfile.STATE_CONNECTED) {
                    reconnectAttempt = 0
                    val dev = gatt.device
                    prefs.edit().putString(KEY_SAVED_ADDRESS, dev.address).apply()
                    val knownName = discoveredMap[dev.address]?.name ?: dev.name ?: MidProtocol.DEVICE_NAME
                    MidStateStore.update {
                        it.copy(
                            deviceName = knownName,
                            deviceAddress = dev.address,
                            savedAddress = dev.address,
                            bondStatus = bondStateToLabel(dev.bondState)
                        )
                    }

                    // Negosiasi MTU 247 sesuai docs/PROTOCOL.md sebelum discoverServices
                    val mtuReqOk = gatt.requestMtu(MidProtocol.TARGET_MTU)
                    mainHandler.removeCallbacks(mtuFallbackRunnable)
                    if (mtuReqOk) {
                        mainHandler.postDelayed(mtuFallbackRunnable, 1500L)
                    } else {
                        gatt.discoverServices()
                    }
                } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                    closeGatt()
                    if (autoReconnectDesired) {
                        scheduleReconnect("Koneksi terputus (status $status), menunggu AvanzaMID...")
                    } else {
                        updateStatus(BleConnectionStatus.IDLE, "Terputus dari AvanzaMID.")
                    }
                }
            }
        }

        override fun onMtuChanged(gatt: BluetoothGatt, mtu: Int, status: Int) {
            mainHandler.post {
                if (gatt !== activeGatt) return@post
                mainHandler.removeCallbacks(mtuFallbackRunnable)
                if (status == BluetoothGatt.GATT_SUCCESS && mtu >= 23) {
                    currentMtu = mtu
                    MidStateStore.update { it.copy(negotiatedMtu = mtu) }
                }
                gatt.discoverServices()
            }
        }

        override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
            mainHandler.post {
                if (gatt !== activeGatt) return@post
                if (status != BluetoothGatt.GATT_SUCCESS) {
                    closeGatt()
                    scheduleReconnect("Gagal membaca service GATT ($status), mencoba ulang...")
                    return@post
                }

                val service = gatt.getService(MidProtocol.SERVICE_UUID)
                val rxChar = service?.getCharacteristic(MidProtocol.RX_CHAR_UUID)
                val txChar = service?.getCharacteristic(MidProtocol.TX_CHAR_UUID)

                if (service == null || rxChar == null || txChar == null) {
                    // Jika board ESP32-C3 bekas proyek lain (mis. 'Lokana'), Android sering menyimpan
                    // cache tabel GATT lama. Paksa refresh GATT cache sekali lalu discover ulang!
                    if (!cacheRefreshAttempted && refreshAndroidGattCache(gatt)) {
                        cacheRefreshAttempted = true
                        MidStateStore.update {
                            it.copy(statusNote = "Menyegarkan cache GATT lama Android, membaca ulang service...")
                        }
                        mainHandler.postDelayed({ activeGatt?.discoverServices() }, 400L)
                        return@post
                    }
                    closeGatt()
                    scheduleReconnect(
                        "Cache Bluetooth lama terdeteksi. Buka Pengaturan Bluetooth HP -> Lupakan 'Lokana', lalu sambung ulang."
                    )
                    return@post
                }

                rxCharacteristic = rxChar
                txCharacteristic = txChar

                enableTxNotifications(gatt, txChar)
            }
        }

        override fun onDescriptorWrite(
            gatt: BluetoothGatt,
            descriptor: BluetoothGattDescriptor,
            status: Int
        ) {
            mainHandler.post {
                if (gatt !== activeGatt) return@post
                if (descriptor.uuid == MidProtocol.CCCD_UUID) {
                    val ok = (status == BluetoothGatt.GATT_SUCCESS)
                    MidStateStore.update {
                        it.copy(
                            txNotifyEnabled = ok,
                            bondStatus = bondStateToLabel(gatt.device.bondState)
                        )
                    }
                    if (ok) {
                        updateStatus(
                            BleConnectionStatus.CONNECTED,
                            "Terhubung ke AvanzaMID (MTU $currentMtu, Notify Alert Aktif)."
                        )
                    } else {
                        // Bila gagal karena link belum selesai bonding/enkripsi, mulai pairing
                        if (gatt.device.bondState == BluetoothDevice.BOND_NONE) {
                            gatt.device.createBond()
                        }
                        updateStatus(
                            BleConnectionStatus.CONNECTED,
                            "Terhubung (menunggu konfirmasi pairing BLE...)."
                        )
                    }
                }
            }
        }

        // Android 13+ (API 33+)
        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray
        ) {
            if (characteristic.uuid == MidProtocol.TX_CHAR_UUID) {
                handleIncomingTxBytes(value)
            }
        }

        // Android 8.0 - 12L (API 26 - 32)
        @Deprecated("Deprecated in API 33")
        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic
        ) {
            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU &&
                characteristic.uuid == MidProtocol.TX_CHAR_UUID
            ) {
                @Suppress("DEPRECATION")
                val bytes = characteristic.value ?: return
                handleIncomingTxBytes(bytes)
            }
        }

        override fun onCharacteristicWrite(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int
        ) {
            mainHandler.post {
                if (gatt !== activeGatt) return@post
                writeInFlight = false
                val rxChar = rxCharacteristic
                if (rxChar != null) {
                    drainWriteQueue(gatt, rxChar)
                }
            }
        }
    }

    private fun enableTxNotifications(gatt: BluetoothGatt, txChar: BluetoothGattCharacteristic) {
        gatt.setCharacteristicNotification(txChar, true)
        val cccd = txChar.getDescriptor(MidProtocol.CCCD_UUID)
        if (cccd == null) {
            updateStatus(BleConnectionStatus.CONNECTED, "Terhubung (tanpa CCCD 0x2902).")
            return
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            gatt.writeDescriptor(cccd, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
        } else {
            @Suppress("DEPRECATION")
            cccd.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
            @Suppress("DEPRECATION")
            gatt.writeDescriptor(cccd)
        }
    }

    private fun drainWriteQueue(gatt: BluetoothGatt, rxChar: BluetoothGattCharacteristic) {
        if (writeInFlight || txWriteQueue.isEmpty()) return
        val nextChunk = txWriteQueue.pollFirst() ?: return

        val supportsNoResp =
            (rxChar.properties and BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE) != 0
        val writeType = if (supportsNoResp) {
            BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        } else {
            BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        }

        val started = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            gatt.writeCharacteristic(rxChar, nextChunk, writeType) == BluetoothGatt.GATT_SUCCESS
        } else {
            @Suppress("DEPRECATION")
            rxChar.writeType = writeType
            @Suppress("DEPRECATION")
            rxChar.value = nextChunk
            @Suppress("DEPRECATION")
            gatt.writeCharacteristic(rxChar)
        }

        writeInFlight = started
    }

    private fun handleIncomingTxBytes(rawBytes: ByteArray) {
        val copy = rawBytes.copyOf()
        mainHandler.post {
            val lines = lineReassembler.feedChunk(copy)
            val timeFmt = SimpleDateFormat("HH:mm:ss", Locale.getDefault())
            for (line in lines) {
                val nowStr = timeFmt.format(Date())
                val parsed = MidProtocol.parseAlertLine(line)
                if (parsed != null) {
                    MidStateStore.update { st ->
                        st.copy(
                            lastRawRxFrame = line,
                            lastAlertCode = "${parsed.code} — ${parsed.titleId}",
                            lastAlertSpeech = parsed.speechIndonesian,
                            lastAlertTimestamp = nowStr,
                            alertCount = st.alertCount + 1
                        )
                    }
                    onAlertReceived(parsed)
                    continue
                }

                val tlm = MidProtocol.parseTelemetryLine(line)
                if (tlm != null) {
                    MidStateStore.update { st ->
                        st.copy(
                            lastRawRxFrame = line,
                            liveTelemetry = tlm
                        )
                    }
                    onTelemetryReceived(tlm)
                } else {
                    MidStateStore.update { st ->
                        st.copy(lastRawRxFrame = "$line ($nowStr)")
                    }
                }
            }
        }
    }

    private fun scheduleReconnect(note: String) {
        if (!autoReconnectDesired) return
        reconnectAttempt++
        val delayMs = (reconnectAttempt * 2_000L).coerceIn(2_000L, 8_000L)
        updateStatus(BleConnectionStatus.RECONNECTING, note)
        mainHandler.removeCallbacks(reconnectRunnable)
        mainHandler.postDelayed(reconnectRunnable, delayMs)
    }

    private fun closeGatt() {
        mainHandler.removeCallbacks(mtuFallbackRunnable)
        rxCharacteristic = null
        txCharacteristic = null
        txWriteQueue.clear()
        writeInFlight = false
        val gatt = activeGatt
        activeGatt = null
        if (gatt != null) {
            try { gatt.disconnect() } catch (_: Exception) {}
            try { gatt.close() } catch (_: Exception) {}
        }
        MidStateStore.update { it.copy(txNotifyEnabled = false) }
    }

    private fun updateStatus(status: BleConnectionStatus, note: String) {
        MidStateStore.update {
            it.copy(connectionStatus = status, statusNote = note)
        }
        onConnectionStatusChanged(status)
    }

    private fun registerReceiversIfNeeded() {
        if (receiversRegistered) return
        val filter = IntentFilter().apply {
            addAction(BluetoothAdapter.ACTION_STATE_CHANGED)
            addAction(BluetoothDevice.ACTION_BOND_STATE_CHANGED)
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            appContext.registerReceiver(btStateReceiver, filter, Context.RECEIVER_NOT_EXPORTED)
        } else {
            appContext.registerReceiver(btStateReceiver, filter)
        }
        receiversRegistered = true
    }

    private fun unregisterReceiversIfNeeded() {
        if (!receiversRegistered) return
        receiversRegistered = false
        try {
            appContext.unregisterReceiver(btStateReceiver)
        } catch (_: Exception) {
        }
    }

    private fun bondStateToLabel(bondState: Int): String = when (bondState) {
        BluetoothDevice.BOND_BONDED -> "Tersanding (Bonded)"
        BluetoothDevice.BOND_BONDING -> "Sedang Pairing..."
        else -> "Belum Pairing"
    }

    /**
     * Memaksa Android menghapus tabel GATT lama yang tersimpan di cache OS (sangat berguna
     * ketika board ESP32-C3 yang sama sebelumnya pernah di-pair dengan nama proyek lain).
     */
    private fun refreshAndroidGattCache(gatt: BluetoothGatt): Boolean {
        return try {
            val refreshMethod = gatt.javaClass.getMethod("refresh")
            (refreshMethod.invoke(gatt) as? Boolean) ?: true
        } catch (_: Exception) {
            false
        }
    }

    companion object {
        private const val PREFS_NAME = "avanza_mid_prefs"
        private const val KEY_SAVED_ADDRESS = "saved_ble_mac"
        private const val SCAN_WINDOW_MS = 10_000L
    }
}
