#include "WebConfig.h"
#include <WiFi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

WebConfig::WebConfig() : server_(Config::WEB_HTTP_PORT) {}

void WebConfig::begin(SystemState& state) {
    // Pastikan radio Wi-Fi benar-benar mati saat boot normal (hanya BLE yang jalan)
    WiFi.mode(WIFI_OFF);
    running_       = false;
    exitScheduled_ = false;
    (void)state;
}

void WebConfig::start(
    SystemState& state,
    ConfigManager& config,
    SensorManager& sensors,
    AlarmManager& alarm
) {
    if (running_) {
        return;
    }

    statePtr_      = &state;
    configPtr_     = &config;
    sensorsPtr_    = &sensors;
    alarmPtr_      = &alarm;
    exitScheduled_ = false;

    WiFi.mode(WIFI_AP);
    const bool apOk = WiFi.softAP(Config::WEB_AP_SSID, Config::WEB_AP_PASS);
    const IPAddress apIp = WiFi.softAPIP();

    dnsServer_.setErrorReplyCode(DNSReplyCode::NoError);
    dnsServer_.start(Config::WEB_DNS_PORT, "*", apIp);

    if (!routesBound_) {
        registerRoutes();
        routesBound_ = true;
    }
    server_.begin();
    running_ = true;

    Serial.printf("[WEB] Wi-Fi AP '%s' %s | Password='%s' | Buka http://%s\n",
                  Config::WEB_AP_SSID,
                  apOk ? "AKTIF" : "GAGAL",
                  Config::WEB_AP_PASS,
                  apIp.toString().c_str());
}

void WebConfig::stop(SystemState& state) {
    if (!running_) {
        state.webConfigActive = false;
        return;
    }

    server_.stop();
    dnsServer_.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);

    running_              = false;
    exitScheduled_        = false;
    state.webConfigActive = false;

    Serial.println(F("[WEB] Portal WebConfig dimatikan, radio Wi-Fi OFF."));
}

void WebConfig::update(SystemState& state) {
    if (!running_) {
        return;
    }

    dnsServer_.processNextRequest();
    server_.handleClient();

    // Tunda pemutusan AP ~250 ms berbasis millis() agar respons HTTP /exit terkirim tuntas ke browser HP
    if (exitScheduled_ && (uint32_t)(state.nowMs - exitAtMs_) >= 250UL) {
        exitScheduled_        = false;
        state.webConfigActive = false;
    }
}

void WebConfig::registerRoutes() {
    server_.on("/", HTTP_GET, [this]() { handleRoot(); });
    server_.on("/save", HTTP_POST, [this]() { handleSave(); });
    server_.on("/reset-oil", HTTP_POST, [this]() { handleResetOil(); });
    server_.on("/reset-max", HTTP_POST, [this]() { handleResetMaxTemp(); });
    server_.on("/exit", HTTP_POST, [this]() { handleExit(); });

    // Redirect semua permintaan captive portal Android/iOS ke halaman utama 192.168.4.1
    server_.onNotFound([this]() {
        server_.sendHeader("Location", "http://192.168.4.1/", true);
        server_.send(302, "text/plain", "");
    });
}

void WebConfig::handleRoot() {
    if (statePtr_ == nullptr) {
        server_.send(500, "text/plain", "State belum siap");
        return;
    }
    const SystemState& st = *statePtr_;

    String bannerHtml = "";
    if (server_.hasArg("msg")) {
        const String m = server_.arg("msg");
        const char* text = nullptr;
        if (m == "saved")     text = "Pengaturan kalibrasi & pengingat berhasil disimpan ke NVS.";
        else if (m == "oil")  text = "Odometer ganti oli berhasil direset ke 0.00 km.";
        else if (m == "max")  text = "Rekor suhu maksimum berhasil direset.";

        if (text != nullptr) {
            bannerHtml = "<div class='ok'>";
            bannerHtml += text;
            bannerHtml += "</div>";
        }
    }

    char liveTempBuf[48];
    if (st.engineTempValid) {
        snprintf(liveTempBuf, sizeof(liveTempBuf), "%.1f &deg;C (%s)",
                 st.engineTempFilteredC, engineStatusToString(st.engineStatus));
    } else {
        snprintf(liveTempBuf, sizeof(liveTempBuf), "SENSOR ERR (%s)",
                 ntcFaultToString(st.ntcFault));
    }

    char maxTempBuf[32];
    if (st.maxEngineTempC > -50.0f) {
        snprintf(maxTempBuf, sizeof(maxTempBuf), "%.1f &deg;C", st.maxEngineTempC);
    } else {
        snprintf(maxTempBuf, sizeof(maxTempBuf), "Belum tercatat");
    }

    char cabinBuf[48];
    if (st.cabinValid) {
        snprintf(cabinBuf, sizeof(cabinBuf), "%.1f &deg;C | RH %.0f%% | DP %.1f &deg;C",
                 st.cabinTempC, st.cabinHumidityRh, st.cabinDewPointC);
    } else {
        snprintf(cabinBuf, sizeof(cabinBuf), "Menunggu DHT22 / --");
    }

    const float oilKm  = st.oilDistanceMeters / 1000.0f;
    const float remKm  = (st.oilIntervalKm > oilKm) ? (st.oilIntervalKm - oilKm) : 0.0f;

    char numBuf[24];
    String html;
    html.reserve(3400);

    html += F("<!DOCTYPE html><html lang='id'><head><meta charset='utf-8'>"
              "<meta name='viewport' content='width=device-width,initial-scale=1'>"
              "<title>Car MID Avanza 2012</title>"
              "<style>"
              "*{box-sizing:border-box}body{font-family:system-ui,-apple-system,sans-serif;"
              "background:#0f172a;color:#f1f5f9;margin:0;padding:14px;line-height:1.45}"
              ".wrap{max-width:460px;margin:0 auto}"
              "h1{font-size:1.15rem;margin:0 0 4px;color:#38bdf8}"
              ".sub{font-size:.8rem;color:#94a3b8;margin-bottom:12px}"
              ".card{background:#1e293b;border:1px solid #334155;border-radius:10px;padding:13px;margin-bottom:12px}"
              ".card h2{font-size:.92rem;margin:0 0 10px;color:#cbd5e1;border-bottom:1px solid #334155;padding-bottom:6px}"
              ".row{display:flex;justify-content:space-between;align-items:center;padding:5px 0;font-size:.88rem;gap:8px}"
              ".val{font-weight:700;font-family:monospace;font-size:.95rem;color:#f8fafc}"
              "label{display:block;font-size:.83rem;color:#cbd5e1;margin:9px 0 4px}"
              ".hint{font-size:.74rem;color:#94a3b8;margin-top:2px}"
              "input[type=number]{width:100%;padding:9px 10px;border-radius:7px;border:1px solid #475569;"
              "background:#0f172a;color:#f8fafc;font-size:.95rem}"
              "button{width:100%;padding:10px 12px;border:0;border-radius:8px;font-weight:600;font-size:.9rem;cursor:pointer;margin-top:8px}"
              ".btn-p{background:#0284c7;color:#fff}.btn-w{background:#b45309;color:#fff}"
              ".btn-s{background:#334155;color:#e2e8f0}.btn-sm{width:auto;padding:6px 11px;margin:0;font-size:.8rem}"
              ".ok{background:#064e3b;border:1px solid #10b981;color:#d1fae5;padding:9px 11px;border-radius:8px;font-size:.84rem;margin-bottom:12px}"
              "</style></head><body><div class='wrap'>"
              "<h1>Car MID Avanza 2012</h1>"
              "<div class='sub'>Portal Konfigurasi NVS (Mode Wi-Fi AP &bull; BLE Nonaktif)</div>");

    html += bannerHtml;

    // Kartu 1: Status Live & Tombol Reset (Suhu Maksimum + Odometer Oli)
    html += F("<div class='card'><h2>Status Sensor &amp; Rekor NVS</h2>");
    html += F("<div class='row'><span>Suhu Mesin Aktual</span><span class='val'>");
    html += liveTempBuf;
    html += F("</span></div>");

    html += F("<div class='row'><span>Kabin DHT22</span><span class='val'>");
    html += cabinBuf;
    html += F("</span></div>");

    html += F("<div class='row'><span>Suhu Maksimum: <strong class='val'>");
    html += maxTempBuf;
    html += F("</strong></span>"
              "<form method='POST' action='/reset-max' style='margin:0'>"
              "<button class='btn-w btn-sm' type='submit'>Reset Maks</button></form></div>");

    snprintf(numBuf, sizeof(numBuf), "%.2f / %.0f km", oilKm, st.oilIntervalKm);
    html += F("<div class='row'><span>Odometer Oli: <strong class='val'>");
    html += numBuf;
    html += F("</strong></span>"
              "<form method='POST' action='/reset-oil' style='margin:0'>"
              "<button class='btn-w btn-sm' type='submit'>Reset Oli</button></form></div>");

    snprintf(numBuf, sizeof(numBuf), "%.1f km", remKm);
    html += F("<div class='hint'>Sisa jarak menuju pengingat ganti oli: ");
    html += numBuf;
    html += F("</div></div>");

    // Kartu 2: Form Kalibrasi & Ambang Pengingat
    html += F("<div class='card'><h2>Kalibrasi &amp; Pengaturan Ambang</h2>"
              "<form method='POST' action='/save'>");

    snprintf(numBuf, sizeof(numBuf), "%.2f", st.ntcOffsetC);
    html += F("<label>Offset Suhu Mesin NTC (&deg;C)</label>"
              "<input type='number' name='ntc_off' step='0.1' min='-15' max='15' required value='");
    html += numBuf;
    html += F("'><div class='hint'>Ditambahkan ke pembacaan NTC (-15.0 s.d. +15.0 &deg;C).</div>");

    snprintf(numBuf, sizeof(numBuf), "%.2f", st.voltmeterOffsetV);
    html += F("<label>Offset Voltmeter Aki (V)</label>"
              "<input type='number' name='v_off' step='0.01' min='-3' max='3' required value='");
    html += numBuf;
    html += F("'><div class='hint'>Fitur voltmeter opsional saat ini: ");
    html += st.voltmeterEnabled ? F("AKTIF") : F("NONAKTIF (default)");
    html += F(".</div>");

    snprintf(numBuf, sizeof(numBuf), "%.0f", st.oilIntervalKm);
    html += F("<label>Interval Pengingat Ganti Oli (km)</label>"
              "<input type='number' name='oil_int' step='100' min='500' max='50000' required value='");
    html += numBuf;
    html += F("'><div class='hint'>Akumulasi jarak GPS dari aplikasi Android (500 - 50000 km).</div>");

    snprintf(numBuf, sizeof(numBuf), "%.1f", st.rapidRiseThresholdCPerMin);
    html += F("<label>Ambang Peringatan Kenaikan Cepat (&deg;C / menit)</label>"
              "<input type='number' name='rise_thr' step='0.5' min='2' max='60' required value='");
    html += numBuf;
    html += F("'><div class='hint'>Aktif saat suhu mesin &gt; 90&deg;C (default 8.0 &deg;C/menit).</div>"
              "<button class='btn-p' type='submit'>Simpan Pengaturan ke NVS</button>"
              "</form></div>");

    // Kartu 3: Keluar dari WebConfig
    html += F("<div class='card'>"
              "<form method='POST' action='/exit'>"
              "<button class='btn-s' type='submit'>Selesai &amp; Kembali ke Mode Berkendara (BLE)</button>"
              "</form></div>"
              "</div></body></html>");

    server_.sendHeader("Cache-Control", "no-store");
    server_.send(200, "text/html; charset=utf-8", html);
}

void WebConfig::handleSave() {
    if (statePtr_ == nullptr || configPtr_ == nullptr) {
        server_.send(500, "text/plain", "Internal error");
        return;
    }

    const float ntcOff  = server_.hasArg("ntc_off")  ? server_.arg("ntc_off").toFloat()  : statePtr_->ntcOffsetC;
    const float voltOff = server_.hasArg("v_off")    ? server_.arg("v_off").toFloat()    : statePtr_->voltmeterOffsetV;
    const float oilInt  = server_.hasArg("oil_int")  ? server_.arg("oil_int").toFloat()  : statePtr_->oilIntervalKm;
    const float riseThr = server_.hasArg("rise_thr") ? server_.arg("rise_thr").toFloat() : statePtr_->rapidRiseThresholdCPerMin;

    configPtr_->saveSettings(*statePtr_, ntcOff, voltOff, oilInt, riseThr);
    if (sensorsPtr_ != nullptr) {
        sensorsPtr_->onSimulationChanged(*statePtr_, false);
    }
    if (alarmPtr_ != nullptr) {
        alarmPtr_->update(*statePtr_);
    }

    Serial.printf("[WEB] Simpan NVS -> ntcOff=%.2fC, voltOff=%.2fV, oilInt=%.0fkm, riseThr=%.1fC/m\n",
                  statePtr_->ntcOffsetC,
                  statePtr_->voltmeterOffsetV,
                  statePtr_->oilIntervalKm,
                  statePtr_->rapidRiseThresholdCPerMin);

    server_.sendHeader("Location", "/?msg=saved", true);
    server_.send(303, "text/plain", "");
}

void WebConfig::handleResetOil() {
    if (statePtr_ != nullptr && configPtr_ != nullptr) {
        configPtr_->resetOilOdometer(*statePtr_);
        statePtr_->simOilActive = false;
        if (alarmPtr_ != nullptr) {
            alarmPtr_->update(*statePtr_);
        }
        Serial.println(F("[WEB] Odometer ganti oli direset ke 0 km di NVS."));
    }
    server_.sendHeader("Location", "/?msg=oil", true);
    server_.send(303, "text/plain", "");
}

void WebConfig::handleResetMaxTemp() {
    if (statePtr_ != nullptr && configPtr_ != nullptr) {
        configPtr_->resetMaxEngineTemp(*statePtr_);
        Serial.printf("[WEB] Suhu maksimum NVS direset ke %.1f C.\n", statePtr_->maxEngineTempC);
    }
    server_.sendHeader("Location", "/?msg=max", true);
    server_.send(303, "text/plain", "");
}

void WebConfig::handleExit() {
    if (statePtr_ != nullptr) {
        exitScheduled_ = true;
        exitAtMs_      = statePtr_->nowMs;
    }
    server_.send(
        200,
        "text/html; charset=utf-8",
        "<!DOCTYPE html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<style>body{font-family:sans-serif;background:#0f172a;color:#f1f5f9;padding:24px;text-align:center}"
        ".box{background:#1e293b;border:1px solid #10b981;border-radius:10px;padding:18px;max-width:360px;margin:20px auto}"
        "</style></head><body><div class='box'><h3>Mode WebConfig Ditutup</h3>"
        "<p>Wi-Fi AP dimatikan dan BLE <b>AvanzaMID</b> kembali aktif.</p></div></body></html>"
    );
}
