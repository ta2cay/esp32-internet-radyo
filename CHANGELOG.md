# Sürüm notları

## v2.0.0 — 2026-12-24

### Yeni
- **Deprem:** Kandilli Rasathanesi'nden son depremler 2 dakikada bir alınır. Menüde **Son Depremler** listesi ve ayrıntı ekranı.
  Seçilen büyüklüğü geçen depremde kırmızı tam ekran **DEPREM!** uyarısı (Ayarlar → Deprem uyarısı: Kapalı / 3.5+ / 4.0+ / 4.5+ / 5.0+).
- **Saat / Alarm menüsü:**
  - Alarm: radyo, sesi 30 saniyede yavaşça açarak son istasyonu çalar.
  - Uyku zamanlayıcı: 15 / 30 / 60 / 90 dk; son 30 saniyede ses kısılır.
  - Radyoyu kapat: büyük saatli, kısık ışıklı **bekleme ekranı**.
- **Kablosuz güncelleme (OTA):** `pio run -e netradio_ota -t upload`. Güncelleme sırasında ekranda ilerleme çubuğu.
- **Açılış ekranı:** saat, tarih, oda sıcaklığı ve nem.
- Ayarlar'a **IP** satırı (kablosuz güncelleme için).

### Değişen
- Ekran **1.8" ST7735 (128×160)** oldu; arayüz ve fontlar küçük ekrana göre yeniden düzenlendi.
- Bölüm tablosu `huge_app.csv` → `min_spiffs.csv` (OTA için iki uygulama bölümü).
  **v1'den geçerken bir kez USB ile `upload` ve `uploadfs` yapın.**
- İstasyon listesi 5 kategoride toplandı: Haber / Spor, Türkçe Pop, Slow, Halk / Özgün, Yerel. Çalışmayan yayınlar çıkarıldı.
- `secrets.h`'ye isteğe bağlı `OTA_PASS` (kablosuz güncelleme şifresi) eklendi.

### Kaldırılan
- Dış hava durumu (Open-Meteo) ve 3 günlük tahmin. Yerine oda sıcaklığı / nem kartı kaldı.

### Bağlantı farkları (v1 → v2)
| | v1 (ILI9341 2.8") | v2 (ST7735 1.8") |
|---|---|---|
| Ekran saat / veri | SCK G18 · SDI G23 | SCL G18 · SDA G23 |
| Ekran MISO, dokunmatik CS | G19 · G15 | kullanılmıyor |
| Diğer bütün pinler | aynı | aynı |

## v1.0.0 — 2026-10-26

İlk sürüm: ESP32 + MAX98357A + 2.8" ILI9341 ekran. Kategorili Türk radyoları, favoriler, son dinlenenler,
spektrum çubukları, DHT11 oda kartı, Open-Meteo hava durumu ve 3 günlük tahmin, tek düğmeyle menü.
