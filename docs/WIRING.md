# Dokumentasi Wiring — Car MID (1-DIN) Avanza 2012 (ESP32-C3 Super Mini)

Dokumen ini menjadi acuan perangkat keras untuk seluruh modul firmware Car MID berbasis **ESP32-C3 Super Mini** (single-core RISC-V, 4MB Flash, BLE 5.0).

---

## 1. Tabel Alokasi Pin ESP32-C3

| Fungsi | Pin ESP32-C3 | Arah / Mode | Catatan Rangkaian |
| --- | --- | --- | --- |
| **OLED 128x32 SDA** | `GPIO6` | I2C SDA | OLED SSD1306 I2C (alamat `0x3C`), pull-up internal modul OLED ke 3.3V |
| **OLED 128x32 SCL** | `GPIO7` | I2C SCL | Clock I2C (400 kHz) |
| **Sensor Suhu Mesin (NTC)** | `GPIO1` | Input `ADC1_CH1` | Pembagi tegangan `2.0 kΩ` (`2x 1 kΩ` seri; atau `2.2 kΩ`) ke 3.3V, NTC 10k ke GND, filter 100 nF ke GND |
| **Sensor Kabin (DHT22)** | `GPIO4` | Digital I/O (1-Wire) | Pull-up 4.7 kΩ – 10 kΩ dari pin DATA ke 3.3V |
| **Sensor Sentuh TTP223** | `GPIO10` | `INPUT` (Aktif HIGH) | Modul TTP223 (`VCC = 3.3V`), output `HIGH` saat disentuh |
| **Buzzer Piezo Pasif** | `GPIO20` | `OUTPUT` LEDC (`~4 kHz`) | TDK PS1240 lewat NPN (basis `1 kΩ`, pull-down `10 kΩ`), resistor `1 kΩ` paralel buzzer |
| **Voltmeter Aki *(Opsional)*** | `GPIO0` | Input `ADC1_CH0` | Pembagi tegangan 100 kΩ (ke +ACC/Aki) & 15 kΩ (ke GND) + 100 nF ke GND. Default nonaktif di firmware |
| **Cadangan CAN TX *(Fase 2)*** | `GPIO3` | *Dilarang dipakai* | Dicadangkan untuk transceiver CAN (SN65HVD230 / TJA1051) fase berikutnya |
| **Cadangan CAN RX *(Fase 2)*** | `GPIO5` | *Dilarang dipakai* | Dicadangkan untuk transceiver CAN fase berikutnya |

> **Catatan Strapping Pin ESP32-C3:**
>
> - `GPIO8` (onboard LED pada kebanyakan Super Mini) dan `GPIO9` (tombol BOOT internal) dibiarkan bebas agar proses flashing USB CDC dan boot normal tidak terganggu.
> - `GPIO2` juga merupakan strapping pin; tidak digunakan pada desain ini.

---

## 2. Detail Rangkaian Per Sub-Sistem

### A. Catu Daya Otomotif (ACC 12V -> 5V/3.3V)

Lingkungan kelistrikan mobil memiliki lonjakan tegangan (*load dump*, *cranking transient*, noise alternator). Urutan jalur daya dari jalur **ACC (+12V switched)**:

1. **Sekring (Fuse):** Blade/glass fuse 1A–2A sedekat mungkin dengan titik tap ACC.
2. **TVS Diode Otomotif:** Bidirectional/Unidirectional TVS (mis. `SMBJ18A` atau `P6KE18A`) ke GND untuk memangkas spike transien setelah sekring.
3. **Proteksi Polaritas Terbalik:** Dioda Schottky (`SS34` / `1N5822`) seri atau P-MOSFET high-side.
4. **Buck Converter DC-DC:** Step-down otomotif (input hingga ≥28V–40V) ke **5.0V** masuk ke pin `5V`/`VBUS` ESP32-C3 Super Mini (regulator LDO onboard menurunkan ke 3.3V), dengan kapasitor elektrolit + keramik 100 nF di output.

### B. Sensor NTC 10k Waterproof (Rumah Thermostat)

- **Tipe NTC:** $R_{25} = 10\text{ k}\Omega$, $\beta = 3435\text{ K}$, ring/threaded waterproof probe dipasang pada rumah thermostat.
- **Skema Rangkaian (Terpasang `2x 1 kΩ` Seri = `2.0 kΩ`):**

  ```text
  3.3V ───[ 1 kΩ ]───[ 1 kΩ ]────────┬───> GPIO1 (ADC1)
          (R_pullup = 2000 Ω)        │
                         ┌───────────┴───────────┐
                         │                       │
                    [ NTC 10k ]             [ C 100 nF ]
                         │                       │
                        GND                     GND
  ```

- **Persamaan Tegangan & Resistansi (`NTC_SERIES_RESISTOR_OHM = 2000.0f`):**
  $$R_{\text{ntc}} = 2000 \times \frac{V}{V_{\text{supply}} - V}$$
  - Saat mesin dingin ($25^\circ\text{C}$, $10\text{ k}\Omega$): $V \approx 2.75\text{ V}$
  - Saat suhu kerja ($85^\circ\text{C}$, $\approx 1.45\text{ k}\Omega$ pada $\beta = 3435\text{ K}$): $V \approx 1.39\text{ V}$
  - Saat overheat ($105^\circ\text{C}$, $\approx 820\text{ }\Omega$ pada $\beta = 3435\text{ K}$): $V \approx 0.96\text{ V}$
  - **Probe Putus (Open):** $V > 2.90\text{ V}$ (`NTC_PROBE_OPEN_VOLTAGE_V = 2.90f`; telah diverifikasi di perangkat ESP32-C3 di mana saturasi ADC1 `4095` berada pada $\approx 2.938\text{ V}$).
  - **Probe Korslet ke GND (Short):** $V < 0.10\text{ V}$ (`NTC_PROBE_SHORT_VOLTAGE_V = 0.10f`).
- **Tips Pengkabelan ke Ruang Mesin:** Gunakan kabel *twisted-pair* berpelindung (*shielded*), hubungkan *shield* ke GND di satu sisi saja (sisi modul dashboard, jangan di blok mesin) untuk mencegah *ground loop*.

### C. Penggerak Buzzer Piezo Pasif (TDK PS1240 + Low-Side NPN, LEDC ~4 kHz)

```text
+5V (atau +3.3V) ───┬───────────────┬───> (+) Piezo Pasif TDK PS1240
                    │               │
                 [ 1 kΩ ]       ( Piezo )
                    │               │
                    └───────────────┴───> (-) ───> Kolektor (C) NPN (2N2222 / S8050)

GPIO20 (LEDC ~4 kHz) ───┬───[ 1 kΩ ]─────────────> Basis (B) NPN
                        │
                     [ 10 kΩ ]
                        │
                       GND ──────────────────────> Emitor (E) NPN
```

- **Wajib Buzzer Pasif dengan LEDC:** Elemen piezo pasif (`TDK PS1240`, frekuensi resonansi `~4 kHz`) harus digerakkan sinyal gelombang persegi PWM LEDC sekitar `4 kHz` (duty `50%` saat bunyi, `0%` saat diam), **bukan** `digitalWrite(HIGH)`.
- **Resistor `1 kΩ` paralel dengan buzzer:** Karena elemen piezo bersifat kapasitif, resistor `1 kΩ` paralel wajib dipasang untuk membuang muatan piezo saat transistor NPN *off* agar membran bergetar penuh.
- **Pull-down `10 kΩ` di basis:** Memastikan transistor NPN benar-benar mati (*cut-off*) saat boot/reset sehingga tidak ada arus bocor melewati resistor `1 kΩ` paralel saat diam.

### D. Sensor Sentuh TTP223 (Tombol Navigasi / Mute / WebConfig)

```text
3.3V ──────────────> VCC  [ Modul TTP223 ]
GND  ──────────────> GND  [  (Mode A/B   ]
GPIO10 (INPUT) <──── I/O  [   Default)   ]
```

- **Logika Output:** Default TTP223 (jumper `A` & `B` terbuka) mengeluarkan logika **aktif `HIGH`** (`3.3V`) selama jari menyentuh pad, dan `LOW` (`0V`) saat dilepas. Gunakan `pinMode(GPIO10, INPUT)`.
- **Auto-Kalibrasi Saat Boot:** TTP223 melakukan kalibrasi kapasitansi lingkungan selama ~0,5 detik pertama setelah diberi daya. Jangan menyentuh pad saat baru menyala dan **jangan** mengandalkan deteksi tahan tombol saat boot; mode WebConfig dipicu dengan **menahan sentuhan 5 detik setelah boot selesai**.
- **Catatan Auto-Release TTP223:** Chip TTP223 memiliki fitur *max-on time* (melepas output ke `LOW` otomatis setelah disentuh terus-menerus sekitar ~10–12 detik). Ambang tahan `5 detik` aman di bawah batas tersebut, namun tetap wajib diuji durasinya di perangkat fisik.

### E. Voltmeter Aki *(Opsional, Default Mati di Firmware)*

```text
+12V ACC (sebelum buck, sesudah sekring/dioda) ───[ 100 kΩ ]───┬───> GPIO0 (ADC1)
                                                               │
                                                   ┌───────────┴───────────┐
                                                   │                       │
                                              [ 15 kΩ ]               [ 100 nF ]
                                                   │                       │
                                                  GND                     GND
```

- Faktor pembagi ideal: $\frac{100 + 15}{15} = 7.6667$. Pada tegangan sistem pengisian $14.4\text{ V}$, tegangan di `GPIO0` adalah $\approx 1.88\text{ V}$ (aman di dalam rentang linear ADC1 ESP32-C3).

### F. Modul Bluetooth AUX Terpisah

- Modul penerima audio Bluetooth AUX terhubung ke jalur audio Head Unit dan hanya mengambil daya +5V/GND berfilter (atau lewat *ground loop isolator* audio). Modul ini **independen** dan tidak memiliki koneksi data ke ESP32-C3; kontrol lagu dilakukan ESP32-C3 langsung ke HP melalui **BLE HID Consumer Control**.
