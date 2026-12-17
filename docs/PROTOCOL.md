# Spesifikasi Protokol BLE — Car MID Avanza 2012

Dokumen ini menjadi **acuan tunggal (single source of truth)** bagi firmware ESP32-C3 dan aplikasi Android pendamping.

---

## 1. Arsitektur GATT Server (ESP32-C3)

ESP32-C3 menjalankan **satu instance NimBLE Server** yang mengiklankan dan melayani dua layanan sekaligus:

1. **BLE HID Service (`0x1812`) — Consumer Control (Media Keys)**
   - Digunakan langsung oleh sistem operasi Android untuk menerima perintah tombol fisik dashboard:
     - `2x Tekan` -> **Play / Pause** (HID Usage `0x00CD`)
     - `3x Tekan` -> **Scan Next Track** (HID Usage `0x00B5`)
   - Membutuhkan pairing/bonding standar BLE HID dengan HP.

2. **Custom Car MID Telemetry & Alert Service (128-bit UUID)**
   - **Service UUID:** `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` *(atau UUID kustom Car MID di bawah)*
   - Untuk menghindari benturan dengan perangkat NUS generik, digunakan UUID khusus Car MID Avanza:
     - **Service UUID:** `41565A32-3031-3200-8000-00805F9B34FB`
     - **RX Characteristic (HP -> ESP32):** `41565A32-3031-3201-8000-00805F9B34FB`
       - Properties: `WRITE`, `WRITE_NR` (Write Without Response)
     - **TX Characteristic (ESP32 -> HP):** `41565A32-3031-3202-8000-00805F9B34FB`
       - Properties: `NOTIFY` (dengan descriptor CCCD `0x2902`)
   - **Nama Perangkat BLE (Advertising Name):** `AvanzaMID`

---

## 2. Aturan Transport, MTU, dan Framing

1. **Encoding:** UTF-8 / ASCII teks biasa, dipisahkan karakter pipa `|`.
2. **Delimiter Pesan:** Setiap pesan **wajib diakhiri newline `\n`** (`0x0A`). Karakter `\r` (`0x0D`) sebelum `\n` diabaikan (*stripped*) oleh penerima.
3. **Negosiasi MTU:**
   - Kedua sisi meminta MTU hingga `247` byte setelah koneksi terbentuk.
   - Meskipun MTU besar berhasil dinegosiasikan, protokol **tidak boleh mengasumsikan 1 callback BLE Write/Notify = 1 baris utuh**.
4. **Penanganan Pesan Terpotong (Fragmentation / Reassembly):**
   - Penerima menampung byte masuk ke dalam *line buffer* sampai menemukan `\n`.
   - Satu paket BLE dapat berisi potongan pesan, satu pesan utuh, atau lebih dari satu pesan yang digabung.
5. **Batas Panjang Pesan & Teks:**
   - Panjang maksimum satu baris frame (tidak termasuk `\n`): **128 byte**.
   - Jika baris melebihi 128 byte tanpa `\n`, buffer ditandai *overflow*: sisa karakter hingga `\n` berikutnya dibuang agar parser tidak merusak frame berikutnya.
   - Batas field teks musik (`MUS`):
     - `judul`: maksimum **48 byte** (dipotong aman di sisi pengirim & penerima)
     - `artis`: maksimum **36 byte** (dipotong aman di sisi pengirim & penerima)
   - Karakter `|`, `\r`, dan `\n` di dalam judul/artis wajib diganti spasi oleh aplikasi Android sebelum dikirim.

---

## 3. Format Pesan: HP -> ESP32 (Characteristic RX)

### 3.1 Sinkronisasi Waktu (`TIME`)
```text
TIME|HH:MM:SS\n
```
- `HH`: `00`–`23`
- `MM`: `00`–`59`
- `SS`: `00`–`59`
- Dikirim segera saat koneksi GATT siap dan secara berkala (mis. tiap 60 detik).
- Sebelum menerima `TIME` valid pertama, OLED menampilkan `--:--`.

**Contoh:**
```text
TIME|17:45:09\n
```

### 3.2 Kecepatan & Delta Jarak GPS (`SPD`)
```text
SPD|kmh|delta_meter\n
```
- `kmh`: kecepatan saat ini dalam km/jam (angka desimal atau bulat `>= 0`, mis. `62.5` atau `0`).
- `delta_meter`: pertambahan jarak tempuh dalam **meter** sejak paket `SPD` terakhir yang berhasil dikirim (angka desimal atau bulat `>= 0`, mis. `17.4`).
  - Digunakan ESP32 untuk mengakumulasi jarak *trip* sesi ini dan odometer pengingat ganti oli di NVS.
  - Titik GPS dengan akurasi buruk sudah disaring oleh aplikasi Android (saat diam/akurasi buruk: `delta_meter = 0`).

**Contoh:**
```text
SPD|54.2|15.1\n
```

### 3.3 Informasi Lagu (`MUS`)
```text
MUS|judul|artis\n
```
- `judul`: judul lagu yang sedang diputar (kosong jika tidak ada media aktif).
- `artis`: nama artis/penyanyi (kosong jika tidak diketahui).

**Contoh:**
```text
MUS|Separuh Aku|NOAH\n
MUS||\n
```

### 3.4 Navigasi Turn-by-Turn (`NAV` — Fase 2)
```text
NAV|arah|jarak|jalan|eta\n
NAV|OFF\n
```
- `arah`: kode manuver belokan (ASCII huruf besar):
  - `OFF` : navigasi selesai / tidak aktif (boleh disingkat `NAV|OFF\n` atau `NAV|OFF|||\n`)
  - `STR` : lurus (*straight / continue*)
  - `L`   : belok kiri (*turn left*)
  - `R`   : belok kanan (*turn right*)
  - `SL`  : serong / tetap kiri (*slight / keep left*)
  - `SR`  : serong / tetap kanan (*slight / keep right*)
  - `HL`  : belok tajam kiri (*sharp left*)
  - `HR`  : belok tajam kanan (*sharp right*)
  - `UT`  : putar balik (*U-turn*)
  - `RND` : bundaran (*roundabout*)
  - `MRG` : gabung / keluar jalur (*merge / ramp*)
  - `END` : tiba di tujuan (*arrived*)
- `jarak`: jarak menuju manuver berikutnya, maksimum **12 byte** (mis. `150 m`, `1,2 km`).
- `jalan`: nama jalan atau instruksi ringkas, maksimum **44 byte** (karakter `|`, `\r`, `\n` diganti spasi).
- `eta`: estimasi sisa waktu atau jam tiba (opsional, maksimum **16 byte**, mis. `12 mnt` atau `18:45`). Field ke-4 (`|eta`) bersifat opsional agar kompatibel dengan bentuk `NAV|L|150 m|Jl. Sudirman\n`.
- **Perilaku Halaman OLED:** Saat `NAV` aktif pertama kali diterima (`navActive: false -> true`), OLED otomatis berpindah ke halaman Navigasi, namun pengemudi tetap bebas berpindah halaman secara manual dengan tombol `1x`. Saat menerima `NAV|OFF` (atau koneksi BLE terputus), halaman Navigasi dikeluarkan dari siklus tombol `1x` dan layar kembali ke halaman sebelum navigasi dimulai.

**Contoh:**
```text
NAV|L|150 m|Jl. Bypass Ngurah Rai|12 mnt\n
NAV|UT|60 m|Putar balik di depan|8 mnt\n
NAV|END|0 m|Tiba di tujuan|\n
NAV|OFF\n
```

---

## 4. Format Pesan: ESP32 -> HP (Characteristic TX Notify)

Semua notifikasi peringatan memakai awalan `ALT|<KODE>\n`:

| Frame Dikirim | Kondisi Pemicu di ESP32 | Rekomendasi Ucapan TTS Bahasa Indonesia (Android) |
|---|---|---|
| `ALT|ENG_HOT\n` | Suhu mesin masuk status `WARNING` (`98°C` s.d. `< 105°C`) | *"Peringatan, suhu mesin panas."* |
| `ALT|OVERHEAT\n` | Suhu mesin masuk status `OVERHEAT` (`>= 105°C`) | *"Bahaya! Mesin overheat, segera menepi."* |
| `ALT|TEMP_RISE\n` | Suhu mesin `> 90°C` dan laju kenaikan `> ambang` (default `8°C/menit`) | *"Peringatan, suhu mesin naik terlalu cepat."* |
| `ALT|SENSOR_ERR\n` | Probe NTC terdeteksi putus (`open`) atau korslet (`short`) | *"Perhatian, sensor suhu mesin bermasalah."* |
| `ALT|FATIGUE\n` | Waktu nyala mencapai kelipatan 2 jam berkendara | *"Anda sudah berkendara dua jam, silakan beristirahat."* |
| `ALT|OIL\n` | Akumulasi jarak tempuh oli mencapai/melewati interval ganti oli | *"Pengingat, sudah waktunya ganti oli mesin."* |
| `ALT|LOW_BATT\n` | Tegangan aki di bawah ambang batas *(hanya jika fitur voltmeter diaktifkan)* | *"Peringatan, tegangan aki rendah."* |

### Aturan Pengiriman & Anti-Spam Alert
1. **Berbasis Transisi & Cooldown:** ESP32 mengirim `ALT|<KODE>` saat kondisi peringatan baru aktif (atau memburuk, mis. `ENG_HOT` -> `OVERHEAT`), bukan membanjiri ratusan paket per detik.
2. **Sisi Android:** Aplikasi Android menerapkan *debounce / cooldown* per jenis `ALT` agar TTS (dengan *audio ducking*) tidak mengulang kalimat yang sama terus-menerus, kecuali terjadi eskalasi (mis. dari `ENG_HOT` naik ke `OVERHEAT`).

### 4.2 Telemetri Berkala Live & Black Box (`TLM` — Fase 2)
```text
TLM|engC|status|maxC|cabC|rh|dp|oilKm\n
```
Dikirim oleh ESP32 melalui karakteristik **TX Notify (`3202`)** segera saat HP mengaktifkan CCCD Notify dan secara berkala setiap **2 detik** selama terhubung:
- `engC`: suhu mesin terfilter saat ini dalam `°C` (`1` desimal, mis. `84.2`), atau `ERR` bila sensor NTC bermasalah (`SENSOR_ERR`).
- `status`: kode status suhu mesin (`COLD`, `WARMUP`, `NORMAL`, `WARN`, `OVERHEAT`, atau `ERR`).
- `maxC`: rekor suhu mesin maksimum dalam `°C` (`1` desimal, mis. `91.5`), atau `--` bila belum ada data valid.
- `cabC`: suhu kabin DHT22 dalam `°C` (`1` desimal, mis. `27.8`), atau `--` bila DHT22 belum siap.
- `rh`: kelembapan relatif kabin dalam `%` (bulat, mis. `68`), atau `--` bila DHT22 belum siap.
- `dp`: titik embun (*Dew Point*) kabin dalam `°C` (`1` desimal, mis. `21.3`), atau `--` bila DHT22 belum siap.
- `oilKm`: akumulasi odometer oli di NVS dalam `km` (`1` desimal, mis. `1240.5`).

**Contoh:**
```text
TLM|84.2|NORMAL|91.5|27.8|68|21.3|1240.5\n
TLM|ERR|ERR|91.5|28.0|70|22.0|1240.5\n
```
