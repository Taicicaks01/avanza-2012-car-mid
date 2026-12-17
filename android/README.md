# Aplikasi Android — Car MID Avanza 2012

Aplikasi pendamping Kotlin native (`minSdk 26`, `compileSdk 36`, UI minimalis *dark automotive*) untuk berkomunikasi via BLE dengan dashboard **AvanzaMID** (ESP32-C3).

## Fitur Aplikasi

- **Scan, Pairing, & Auto-Reconnect BLE:** Mendukung perangkat `AvanzaMID` yang baru mengiklankan diri maupun yang sudah terhubung di level OS sebagai *BLE HID Media Remote*, lengkap dengan `ScanFilter` agar tetap berjalan ketika layar HP mati.
- **Foreground Service (`connectedDevice|location`):** Menjaga koneksi GATT (`MTU 247` + `CCCD Notify TX`), pemantauan GPS, sinkronisasi jam, dan peringatan suara tetap hidup di latar belakang.
- **Live Monitor & Black Box Grafik Suhu Mesin (`TLM|`):** Menampilkan suhu mesin, kabin, kelembapan `%RH`, titik embun (*Dew Point*), dan jarak oli secara *real-time*, dilengkapi perekam grafik kurva suhu mesin (*peak-preserving decimation* + *touch scrubbing*) hingga 15 riwayat perjalanan terakhir.
- **Navigasi Turn-by-Turn Google Maps (`NAV|`):** Membaca notifikasi navigasi aktif dari Google Maps / Waze (Bahasa Indonesia & Inggris) dan mengirim kode panah belokan, jarak, nama jalan, serta ETA ke layar OLED dashboard.
- **Sinkronisasi Jam (`TIME|`), Info Lagu (`MUS|`), & GPS (`SPD|`):** Mengirim jam otomatis, judul/artis dari `MediaSessionManager`, serta kecepatan & pertambahan jarak GPS yang telah disaring dari *jitter* saat diam.
- **TTS Bahasa Indonesia + Audio Ducking (`ALT|`):** Mengucapkan setiap peringatan dengan `AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK` (otomatis meredam volume musik sementara) dan *anti-spam cooldown* yang tetap mengizinkan eskalasi darurat `OVERHEAT`.

## Perintah Build & Unit Test (Dari Folder `android/`)

```powershell
# Jalankan 11 unit test (protokol, TTS, filter GPS, parser Maps, & Black Box)
.\gradlew.bat verifyProtocolTests

# Build APK Debug (output: app\build\outputs\apk\debug\app-debug.apk)
.\gradlew.bat assembleDebug

# Install ke perangkat Android lewat ADB
adb install -r app\build\outputs\apk\debug\app-debug.apk
```
