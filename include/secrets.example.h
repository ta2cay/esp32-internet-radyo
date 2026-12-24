#pragma once
// Bu dosyayı aynı klasöre "secrets.h" adıyla kopyala ve kendi bilgilerini yaz.
// secrets.h .gitignore'dadır, GitHub'a yüklenmez.

// Wi-Fi (ESP32 yalnızca 2,4 GHz ağlara bağlanır)
constexpr char WIFI_SSID[] = "AG_ADI";
constexpr char WIFI_PASS[] = "SIFRE";

// Kablosuz güncelleme (OTA) şifresi. Kendine göre değiştir ve platformio.ini'deki
// [env:netradio_ota] --auth=... değerine de aynısını yaz.
#define OTA_PASS "radyo1234"
