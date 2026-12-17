# Car MID (1-DIN) Toyota Avanza 2012 — ESP32-C3 + Android

Dashboard informasi mobil (*Multi-Information Display* 1-DIN) untuk **Toyota Avanza 2012** berbasis **ESP32-C3 Super Mini** dengan layar OLED 128x32 I2C, sensor suhu mesin NTC waterproof (`10k B=3435`) di rumah thermostat, sensor kabin DHT22, buzzer piezo pasif mandiri, tombol sentuh TTP223, kontrol musik BLE HID, navigasi *turn-by-turn* Google Maps, *Live Monitor* & *Black Box* grafik suhu mesin, serta aplikasi pendamping Android (Kotlin native).

![Desain Casing 1-DIN Car MID](3D/V1.png)

---

## Fitur Utama

### Firmware ESP32-C3 (Mandiri & Real-Time Non-Blocking)
- **Pemantauan Suhu Mesin Presisi:** Pembacaan ADC milivolt terkalibrasi + filter EMA + histeresis `2,0 °C` + deteksi laju kenaikan suhu cepat (`> 8 °C/menit` di atas `90 °C`) + deteksi kabel sensor putus/korslet (`SENSOR ERR`).
- **Alarm Buzzer Mandiri (Tanpa Ketergantungan HP):** Buzzer piezo pasif `TDK PS1240` digerakkan PWM LEDC `4 kHz` dengan pola nada berbeda untuk `WARNING`, `OVERHEAT`, dan `SENSOR ERR`, dilengkapi fungsi *mute* yang otomatis berbunyi lagi bila kondisi memburuk.
- **Kabin & Kenyamanan:** Sensor `DHT22` menghitung suhu kabin, kelembapan relatif (`%RH`), titik embun (*Dew Point*), dan *Heat Index*.
- **Layar OLED 128x32 + Auto-Dim + Animasi Booting:** Animasi *booting* logo Toyota 30 FPS, peredupan kontras otomatis malam hari (`18:00–05:59`), dan 5 halaman informasi dinamis.
- **BLE Ganda (HID Media + Custom GATT):** Satu server NimBLE melayani tombol media musik (`Play/Pause` & `Next Track`) sekaligus komunikasi dua arah dengan aplikasi Android (`TIME|`, `SPD|`, `MUS|`, `NAV|`, `ALT|`, `TLM|`).
- **Penyimpanan NVS Hemat Usia Flash & Portal WebConfig:** Menyimpan rekor suhu maksimum dan odometer ganti oli dengan *wear-leveling*, serta portal konfigurasi Wi-Fi AP `http://192.168.4.1` tanpa perlu komputer.

### Aplikasi Pendamping Android (Kotlin Native, Minimalist Dark UI)
- **Koneksi Otomatis di Latar Belakang:** *Foreground Service* menjaga koneksi BLE, *auto-reconnect*, GPS, dan suara peringatan tetap aktif walaupun layar HP dimatikan.
- **Peringatan Suara TTS Bahasa Indonesia + Audio Ducking:** Mengucapkan setiap peringatan mesin/istirahat/oli secara jelas dan otomatis mengecilkan volume musik sementara.
- **Live Monitor & Black Box Grafik Suhu Mesin (Fase 2):** Menampilkan suhu mesin, kabin, *dew point*, dan jarak oli secara *real-time*, merekam grafik kurva suhu mesin setiap perjalanan (*peak-preserving decimation* + *touch scrubbing* menit demi menit), serta menyimpan hingga 15 riwayat perjalanan terakhir.
- **Navigasi Turn-by-Turn Google Maps ke OLED (Fase 2):** Mengekstrak arah belokan, jarak, nama jalan, dan ETA dari notifikasi aktif Google Maps / Waze lalu menampilkannya sebagai ikon panah besar di layar OLED dashboard.
- **Sinkronisasi Jam, Info Lagu, & Kecepatan/Jarak GPS:** Mengirim waktu sistem HP, metadata lagu aktif (Spotify, YouTube Music, dll.), serta kecepatan & jarak GPS tersaring (anti-*jitter* saat berhenti).

---

## Struktur Repositori

- [`firmware/`](firmware/) — Proyek PlatformIO (Arduino C++, ESP32-C3 Super Mini) + **26 Unit Test** (Unity)
- [`android/`](android/) — Aplikasi Android pendamping (Kotlin native, `minSdk 26`) + **11 Unit Test** JVM
- [`docs/WIRING.md`](docs/WIRING.md) — Tabel alokasi pin ESP32-C3 & skema kelistrikan otomotif lengkap
- [`docs/PROTOCOL.md`](docs/PROTOCOL.md) — Spesifikasi protokol BLE HID & GATT kustom (acuan kedua sisi)
- [`3D/`](3D/) — File desain cetak 3D casing slot 1-DIN (`.stl`, `.3mf`, dan pratinjau `V1.png`)

---

## Panduan Tombol Sentuh (TTP223 — `GPIO10`)

| Cara Sentuh | Fungsi |
|---|---|
| **1x tekan** | **Saat alarm berbunyi:** mematikan bunyi (*mute*). Jika kondisi memburuk (mis. `WARNING` naik ke `OVERHEAT`), alarm otomatis berbunyi lagi.<br>**Saat kondisi normal:** berpindah halaman OLED secara berurutan. |
| **2x tekan cepat** | **Play / Pause** musik di HP (lewat BLE HID). |
| **3x tekan cepat** | **Next Track** / lagu berikutnya di HP (lewat BLE HID). |
| **Tahan 5 detik** | Masuk atau keluar **Mode Web Config** (Wi-Fi AP). |

### Urutan Halaman OLED (128x32)
1. **Suhu Mesin (Utama)** — Suhu mesin (`°C`), status (`COLD` / `WARMUP` / `NORMAL` / `WARNING` / `OVERHEAT` / `SENSOR ERR`), dan rekor suhu maksimum.
2. **Kabin** — Suhu kabin (`°C`), kelembapan relatif (`%RH`), dan titik embun (*Dew Point*).
3. **Jam + Kecepatan + Trip** — Jam digital (`HH:MM`, tampil `--:--` sebelum tersinkron dari HP), kecepatan GPS (`km/h`), dan jarak *trip* sesi berjalan (`km`).
4. **Musik** — Judul lagu dan nama artis yang sedang diputar di HP (*auto-scroll*).
5. **Navigasi Turn-by-Turn *(Otomatis saat Google Maps aktif)*** — Ikon panah manuver (`30x32 px`), jarak belokan, ETA, dan nama jalan. Otomatis tampil saat rute dimulai, tetap bisa digeser manual dengan tombol `1x`, dan otomatis kembali ke halaman semula saat rute selesai.

*(Saat ada peringatan aktif, layar peringatan selalu mengambil alih tampilan OLED sebagai prioritas tertinggi.)*

### Catatan Pemakaian Tombol
- **Jangan menyentuh tombol saat alat baru menyala:** Selama **1 detik pertama** sejak daya `ACC` masuk, sentuhan diabaikan karena modul TTP223 sedang mengkalibrasi kapasitansi dasar.
- **Irama multi-klik:** Jeda maksimal antar sentuhan untuk `2x` / `3x` tekan adalah **0,35 detik** (`350 ms`). Durasi tiap ketukan maksimal **1,5 detik**.
- **Alarm tetap mandiri:** Buzzer suhu mesin dan tombol *mute* tetap berfungsi penuh tanpa HP.

---

## Mode Web Config (Pengaturan via Browser HP)

1. Setelah dashboard selesai *booting*, **sentuh dan tahan tombol selama 5 detik**.
2. Bluetooth dimatikan sementara dan ESP32-C3 menyalakan Wi-Fi Access Point:
   - **SSID:** `AvanzaMID-Config`
   - **Password:** `avanza2012`
   - **Alamat Web:** `http://192.168.4.1`
3. Sambungkan Wi-Fi HP ke `AvanzaMID-Config`, lalu buka `http://192.168.4.1` di browser untuk mengatur:
   - Offset kalibrasi suhu NTC (`°C`) & voltmeter (`V`)
   - Interval pengingat ganti oli (`km`) & tombol **Reset Odometer Oli**
   - Ambang peringatan kenaikan suhu cepat (`°C/menit` di atas `90 °C`)
   - Melihat & **Reset Rekor Suhu Maksimum**
4. Setelah selesai menyimpan, **tahan tombol 5 detik lagi** (atau pilih keluar di halaman web) untuk mematikan Wi-Fi AP dan menyalakan kembali Bluetooth `AvanzaMID`.

---

## Ambang Status Suhu Mesin

Menggunakan histeresis **2,0 °C** saat suhu turun agar status tidak berkedip di sekitar batas ambang:

| Status | Rentang Suhu Naik | Alarm Buzzer & Notifikasi BLE (`ALT\|...`) |
|---|---|---|
| `COLD` | `< 60 °C` | Tidak |
| `WARMUP` | `60 °C` s.d. `< 75 °C` | Tidak |
| `NORMAL` | `75 °C` s.d. `< 98 °C` | Tidak |
| `WARNING` | `98 °C` s.d. `< 105 °C` | Ya (`ALT\|ENG_HOT`) |
| `OVERHEAT` | `>= 105 °C` | Ya, prioritas tertinggi (`ALT\|OVERHEAT`) |
| `SENSOR ERR` | Probe putus (`V > 2.90 V`) / korslet (`V < 0.10 V`) | Ya (`ALT\|SENSOR_ERR`) |

---

## Perintah Build & Unit Test

### 1. Firmware ESP32-C3 (`firmware/`)

```powershell
# Build firmware utama
pio run -e esp32c3_supermini

# Upload ke ESP32-C3 Super Mini & buka Serial Monitor (115200 baud)
pio run -e esp32c3_supermini -t upload
pio device monitor -b 115200

# Verifikasi kompilasi 26 unit test logika inti
pio test -e test --without-uploading --without-testing
```

*(Ketik `HELP` di Serial Monitor untuk daftar perintah simulasi lengkap seperti `SIM TEMP 101`, `SIM OPEN`, `SIM NAV L|150 m|Jl. Sudirman|12 mnt`, `SIM OFF`, dll.)*

### 2. Aplikasi Android (`android/`)

```powershell
# Jalankan 11 unit test protokol, TTS, GPS, Navigasi Maps, & Black Box + build APK debug
.\gradlew.bat verifyProtocolTests assembleDebug

# Install APK debug ke HP via ADB
adb install -r app\build\outputs\apk\debug\app-debug.apk
```
