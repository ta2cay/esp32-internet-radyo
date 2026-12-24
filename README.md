# ESP32 İnternet Radyosu 📻

![Sürüm](https://img.shields.io/github/v/release/ta2cay/esp32-internet-radyo?label=s%C3%BCr%C3%BCm&color=22d3ee)
![ESP32](https://img.shields.io/badge/ESP32-WROOM--32-E7352C?logo=espressif&logoColor=white)
![PlatformIO](https://img.shields.io/badge/PlatformIO-Arduino-F5822A?logo=platformio&logoColor=white)
![Lisans](https://img.shields.io/badge/lisans-MIT-green)
[![YouTube](https://img.shields.io/badge/YouTube-@TA2CAY-FF0000?logo=youtube&logoColor=white)](https://www.youtube.com/@TA2CAY)

**Telefon yok, bilgisayar yok.** Avuç içi kadar bir ESP32 kartı, küçük renkli bir ekran ve bir hoparlörle
Türk radyolarını Wi-Fi üzerinden çalan masaüstü internet radyosu. Oda sıcaklığını gösterir, depremleri haber verir,
sabah sizi radyoyla uyandırır ve kendini kablosuz günceller.

<p align="center">
  <img src="docs/images/radyo-genel.jpg" alt="ESP32 internet radyosu" width="720">
</p>

> 🎬 **Yapımını adım adım videoda anlattım:** parçalar, devre şeması, kod ve yükleme.
> **[youtube.com/@TA2CAY](https://www.youtube.com/@TA2CAY)** · Beğendiysen abone olmayı unutma! 🔔

---

## İçindekiler

- [Özellikler](#özellikler)
- [Ekranlar](#ekranlar)
- [Malzeme listesi](#malzeme-listesi)
- [Devre şeması](#devre-şeması)
- [Kurulum](#kurulum)
- [Kablosuz güncelleme (OTA)](#kablosuz-güncelleme-ota)
- [Kullanım](#kullanım)
- [Deprem uyarısı](#deprem-uyarısı)
- [Saat, alarm ve uyku](#saat-alarm-ve-uyku)
- [İstasyon listesi](#istasyon-listesi)
- [Sorun giderme](#sorun-giderme)
- [Yazılım nasıl çalışıyor?](#yazılım-nasıl-çalışıyor)
- [Proje yapısı](#proje-yapısı)
- [Sürümler](#sürümler)
- [Lisans](#lisans)
- [English summary](#english-summary)

---

## Özellikler

**📻 Radyo**
- Türk radyoları 5 kategoride: **Haber / Spor, Türkçe Pop, Slow, Halk / Özgün, Yerel**
- MP3 ve AAC yayınları (HTTP, HTTPS, `.pls`)
- Ekranda istasyon adı, şehir, yayın kalitesi (örn. `AAC · 128 kbps`), **çalan program / şarkı** ve hareketli **ses çubukları**
- Çalarken düğmeyi çevirince sıradaki radyoya geçer
- **Favoriler** ve **Son Dinlenenler**
- Wi-Fi koparsa yayın, bağlantı gelince kendiliğinden yeniden başlar
- İstasyon listesi koddan ayrı, `data/stations.json` dosyasında: kodu değiştirmeden düzenlenir

**🎛️ Tek düğme**
- Bütün kullanım tek döner düğmeyle: **çevir = seç, bas = onayla**. Uzun basma yok.
- Ses ayrı bir potansiyometreyle; ekrandaki ses çubuğu anında değişir

**🌡️ Oda**
- DHT11 ile **oda sıcaklığı ve nem**

**🌍 Deprem** *(v2)*
- Kandilli Rasathanesi'nden **son depremler** 2 dakikada bir alınır, menüde listelenir
- Seçtiğiniz büyüklüğün üstündeki depremde ekranda **kırmızı tam ekran uyarı**

**⏰ Saat ve alarm** *(v2)*
- Saat ve tarih internetten (NTP) alınır
- **Alarm:** radyo, sesi yavaşça açarak kendiliğinden çalar
- **Uyku zamanlayıcı:** 15 / 30 / 60 / 90 dakika; kapanmadan önce ses yavaşça kısılır
- **Radyoyu kapat:** büyük saatli **bekleme ekranı**

**⚙️ Ayarlar**
- Parlaklık, gece karartma (23:00–07:00), en yüksek ses sınırı, açılışta ne olacağı, deprem uyarı eşiği

**📡 Kablosuz güncelleme (OTA)** *(v2)*
- İlk yüklemeden sonra yeni sürümler Wi-Fi üzerinden yüklenir, kart bilgisayara takılmaz

---

## Ekranlar

| Radyo çalarken | Menü | Son depremler |
|:---:|:---:|:---:|
| ![Radyo çalarken](docs/images/ekran-caliyor.jpg) | ![Menü](docs/images/ekran-menu.jpg) | ![Son depremler](docs/images/ekran-depremler.jpg) |
| **Saat / Alarm** | **Ayarlar** | **Bekleme ekranı** |
| ![Saat ve alarm](docs/images/ekran-saat-alarm.jpg) | ![Ayarlar](docs/images/ekran-ayarlar.jpg) | ![Bekleme ekranı](docs/images/ekran-bekleme.jpg) |

---

## Malzeme listesi

| Parça | Adet | Not |
|---|:---:|---|
| ESP32-WROOM-32 DevKit (38 pin) | 1 | PSRAM gerekmez |
| 1.8" TFT renkli ekran, ST7735, 128×160 (SPI) | 1 | Arkasında "1.8 128X160 RGB_TFT" yazan modül |
| MAX98357A I2S dijital amfi | 1 | 3 W, D sınıfı |
| Hoparlör 4 Ω, 3 W | 1 | |
| KY-040 döner enkoder (düğmeli) | 1 | **KANAL** düğmesi |
| Potansiyometre 10 kΩ (lineer) | 1 | **SES** düğmesi |
| DHT11 sıcaklık / nem modülü (3 bacaklı) | 1 | Üzerinde direnç olan modül |
| Breadboard ve jumper kablolar | — | Lehim gerekmez |
| 5 V telefon şarj adaptörü + USB kablo | 1 | **En az 1 A** |

> 🔋 **Güç ipucu:** Bir pil ve küçük bir 5 V yükseltici modül ekranı çalıştırmaya yetmedi. Telefon şarj adaptörü en sorunsuz çözüm.

| | |
|:---:|:---:|
| ![Amfi ve hoparlör](docs/images/amfi-hoparlor.jpg) | ![ESP32 ve DHT11](docs/images/esp32-dht11.jpg) |
| MAX98357A amfi ve hoparlör | ESP32 (klemens adaptöründe), DHT11, SES ve KANAL düğmeleri |

---

## Devre şeması

<p align="center">
  <img src="docs/images/devre-semasi.png" alt="Devre şeması" width="900">
</p>

| Modül | Modül pini | ESP32 | Not |
|---|---|---|---|
| **Ekran (ST7735)** | VCC | 3V3 | |
| | GND | GND | |
| | SCL | G18 | SPI saat |
| | SDA | G23 | SPI veri |
| | RST | G16 | |
| | DC | G17 | |
| | CS | G5 | |
| | BLK | G4 | Arka ışık, PWM ile parlaklık |
| **Amfi (MAX98357A)** | VIN | 5V | Hoparlör akımı için 5 V |
| | GND | GND | |
| | BCLK | G14 | |
| | LRC | G13 | |
| | DIN | G25 | |
| | GAIN, SD | — | Boş bırak |
| | + / − | Hoparlör | |
| **KANAL (KY-040)** | + | 3V3 | **5 V'a bağlama**, ESP32 girişleri 3,3 V'tur |
| | GND | GND | |
| | CLK | G32 | |
| | DT | G33 | |
| | SW | G27 | |
| **SES (10k pot)** | Kenar uçlar | 3V3 ve GND | |
| | Orta uç | G35 | ADC1 pini (Wi-Fi açıkken ADC2 okunamaz) |
| **DHT11** | S | G26 | |
| | + | 3V3 | |
| | − | GND | |

**Bütün GND uçları ortak.** Ekran, düğmeler ve sensör 3V3'ten, amfi 5V'tan beslenir.

**Kullanılmaması gereken pinler:** G6–G11 (flash), G12 (açılışta flash voltajını belirler), G0 / G2 (boot).

---

## Kurulum

### 1. Gerekli yazılım
- [VS Code](https://code.visualstudio.com/) + [PlatformIO](https://platformio.org/install/ide?install=vscode) eklentisi
- Kütüphaneler `platformio.ini`'de tanımlı, ilk derlemede **kendiliğinden** iner.

### 2. Projeyi indir
Sağ üstteki **Code → Download ZIP** ile indirip açın ya da:
```bash
git clone https://github.com/ta2cay/esp32-internet-radyo.git
```
VS Code'da **File → Open Folder** ile klasörü açın.

### 3. Wi-Fi bilgilerini yaz
`include/secrets.example.h` dosyasını aynı klasöre **`secrets.h`** adıyla kopyalayıp düzenleyin:
```cpp
constexpr char WIFI_SSID[] = "AG_ADI";
constexpr char WIFI_PASS[] = "SIFRE";
#define OTA_PASS "radyo1234"   // kablosuz güncelleme şifresi, değiştirin
```
> `secrets.h` `.gitignore`'dadır; şifreniz yanlışlıkla GitHub'a gitmez.

### 4. Karta yükle (ilk sefer USB ile)
ESP32'yi USB ile bağlayın. PlatformIO kenar çubuğunda (karınca simgesi) **netradio** altında sırayla:
1. **Upload** → program
2. **Upload Filesystem Image** → istasyon listesi

Ya da terminalde:
```bash
pio run -t upload
pio run -t uploadfs
pio device monitor      # (isteğe bağlı) seri çıktıyı izle
```
> İstasyon listesini değiştirdiğinizde yalnız `uploadfs` yeterli.

---

## Kablosuz güncelleme (OTA)

İlk USB yüklemesinden sonra kartı bilgisayara takmanız gerekmez:

1. Radyo açık ve bilgisayarla **aynı Wi-Fi ağında** olsun.
2. `platformio.ini` içindeki `[env:netradio_ota]` bölümünde `--auth=` değerini `secrets.h`'deki `OTA_PASS` ile aynı yapın.
3. Yükleyin:
   ```bash
   pio run -e netradio_ota -t upload
   pio run -e netradio_ota -t uploadfs    # istasyon listesi
   ```
   VS Code'da: **netradio_ota → Upload**.

Yükleme sırasında radyonun ekranında ilerleme çubuğu görünür (*"Gücü kesmeyin"*). Bitince radyo yeniden başlar.

> `radyo.local` adı bulunamazsa (`Host radyo.local Not Found`), `upload_port`'a radyonun IP adresini yazın.
> IP adresi radyoda **Menü → Ayarlar → IP** satırında yazar.
> Windows Güvenlik Duvarı ilk seferde Python için izin sorarsa **İzin ver** deyin.

---

## Kullanım

Tek kural: **ÇEVİR = seç, BAS = tamam.** Uzun basma yok.

| Durum | Çevir | Bas |
|---|---|---|
| Radyo çalarken | Aynı kategoride önceki / sonraki istasyon (1 s durunca çalar) | Menüyü aç |
| Menüde | Satır seç | Seçili satırı aç |
| İstasyon listesinde | İstasyon seç | Çal ve menüyü kapat |
| Bekleme ekranında | — | Radyoyu aç |

**Menü**
```
◀ Kapat
★ Favoriye ekle / çıkar      (çalan istasyon)
★ Favoriler
◷ Son Dinlenenler
──────────────────────────
▶ Haber / Spor
● Türkçe Pop
● Slow
● Halk / Özgün
● Yerel
──────────────────────────
〰 Son Depremler
🔔 Saat / Alarm
⚙ Ayarlar
```
- Her listenin ilk satırı **◀ Geri**'dir.
- Bir şey çalarken menüde 10 saniye işlem yapılmazsa menü kapanır.
- **Ses:** potansiyometre (0–21).
- Açılışta açılış ekranı gelir, sonra menü açılır. Doğrudan son istasyonun çalması için **Ayarlar → Açılışta: Son istasyon**.

**Ayarlar** (satıra basınca değer değişir)

| Ayar | Değerler |
|---|---|
| Parlaklık | %100 · %75 · %50 · %25 |
| Gece karartma | Açık / Kapalı (23:00–07:00 arası ekran kısılır) |
| En yüksek ses | 21 · 18 · 15 · 12 |
| Açılışta | Menü / Son istasyon |
| Deprem uyarısı | Kapalı · 3.5+ · 4.0+ · 4.5+ · 5.0+ |
| IP | Radyonun ağ adresi (kablosuz güncelleme için) |

**Seri port komutları** (115200 baud, test için): `n` sonraki, `p` önceki istasyon, `c` sonraki kategori, `f` favori ekle / çıkar.

---

## Deprem uyarısı

- Veri: [Boğaziçi Üniversitesi Kandilli Rasathanesi ve Deprem Araştırma Enstitüsü](http://www.koeri.boun.edu.tr/scripts/lst0.asp), 2 dakikada bir.
- **Menü → Son Depremler:** büyüklük, yer ve ne kadar önce olduğu. Bir depreme basınca ayrıntısı (tarih, saat, derinlik) açılır.
- **Ayarlar → Deprem uyarısı** ile eşik seçilir (varsayılan 4.0+). Eşiği geçen ve son 30 dakikada olan bir deprem gelince
  ekranda kırmızı **DEPREM!** uyarısı çıkar. Basınca ya da 1 dakika sonra kendiliğinden kapanır; aynı deprem için
  bir daha uyarmaz (radyo yeniden açılsa bile).

> ⚠️ Bu bir erken uyarı sistemi değildir. Deprem olduktan sonra Kandilli'nin yayımladığı bilgiyi gösterir.

---

## Saat, alarm ve uyku

**Menü → Saat / Alarm**

| Satır | Ne yapar |
|---|---|
| Uyku | Kapalı · 15 · 30 · 60 · 90 dk. Süre dolunca son 30 saniyede ses kısılır ve radyo bekleme ekranına geçer. Etkinken üst çubukta ay simgesi görünür. |
| Alarm | Açık / Kapalı |
| Alarm saati | Basınca düzenleme açılır: çevirerek 5'er dakika ayarlanır, tekrar basınca kaydedilir ve alarm açılır. |
| Radyoyu kapat | Bekleme ekranına geçer: büyük saat, tarih, alarm saati ve oda sıcaklığı; ekran ışığı kısılır. |

Alarm saatinde radyo son dinlenen istasyonu **sesi 30 saniyede yavaşça açarak** çalar (*"Günaydın!"*).

> Açılış ve bekleme ekranının üstündeki **TA2CAY** yazısını `src/main.cpp`'de kendi adınızla değiştirebilirsiniz.

---

## İstasyon listesi

İstasyonlar `data/stations.json` dosyasındadır:

```json
{
  "categories": [
    {
      "name": "Türkçe Pop",
      "stations": [
        { "name": "Kral Pop", "url": "https://...", "city": "İstanbul" },
        { "name": "Radyo Viva", "url": "http://..." }
      ]
    }
  ]
}
```

- `city` isteğe bağlıdır; ekranda istasyon adının altında görünür.
- Kategori rengi adından seçilir (`haber` mavi, `pop` turkuaz, `slow` pembe, `halk` turuncu...).
- **Yerel** kategorisine kendi şehrinizin radyolarını ekleyebilirsiniz.
- Listedeki istasyonlar cihazda denenmiştir. Değişiklikten sonra `uploadfs` (ya da `netradio_ota -t uploadfs`) yeterli.

**Yeni istasyon bulma:** [radio-browser.info](https://www.radio-browser.info/) ve [fmstream.org](https://fmstream.org/). Doğrudan MP3 / AAC akış adresi gerekir.

> ⚠️ **HLS (`.m3u8`) yayınları çalmaz.** Bunlar için PSRAM'li bir kart (ESP32-WROVER) gerekir.

**Toplu deneme:** `src/main.cpp`'de `#define STATION_SCAN 1` yapılırsa açılışta her istasyon 15 saniye denenir ve seri porta `CALISIYOR` / `yok` raporu yazılır.

---

## Sorun giderme

| Belirti | Çözüm |
|---|---|
| Ekran açılmıyor / kart kendiliğinden yeniden başlıyor | Güç yetmiyor. En az 1 A'lik 5 V telefon adaptörü kullanın; pil + küçük yükseltici modül yetmeyebilir. |
| Ekran beyaz kalıyor | Ekran kablolarını ve 3V3 beslemesini kontrol edin. |
| Renkler ters (kırmızı ↔ mavi) ya da kenarda çöp piksel | `platformio.ini`'de `ST7735_REDTAB` yerine `ST7735_BLACKTAB` veya `ST7735_GREENTAB` deneyin. |
| Görüntü bozuluyor | Kabloları kısaltın; `SPI_FREQUENCY` 10 MHz'te kalsın. |
| Ekranda **"Yayın yok"** | İstasyon adresi değişmiş olabilir. Seri monitörde `[audio]` satırlarına bakın, başka istasyon deneyin. |
| Ses ara ara kesiliyor | Wi-Fi zayıf. Radyoyu modeme yaklaştırın. |
| Wi-Fi'ye bağlanmıyor | ESP32 yalnızca **2,4 GHz** ağlara bağlanır. Seri monitörde görülen ağ listesine bakın. |
| Düğme ters yöne gidiyor | `src/main.cpp`'de `ENC_REVERSE = true` yapın. |
| Oda kartında "Sensör yok" | DHT11 bağlantısını kontrol edin (S → G26). |
| Kablosuz yükleme bulamıyor | Radyo açık ve aynı ağda mı? `upload_port`'a IP yazın, şifreyi kontrol edin, güvenlik duvarına izin verin. |

---

## Yazılım nasıl çalışıyor?

ESP32'nin iki çekirdeği ve 320 KB RAM'i aynı anda yayın çözme, ekran, deprem verisi ve sensör için dikkatli kullanılmalı.

| Konu | Çözüm |
|---|---|
| **Ses takılmaması** | `loop()` her turda `audio.loop()`'u çağırır. Ekran hiçbir zaman tamamen yeniden çizilmez: her bölgenin bir "kirli" bayrağı vardır ve bir turda en fazla bir bölge çizilir. |
| **Deprem ve sensör** | Ayrı FreeRTOS görevlerinde, **çekirdek 0**'da çalışır; HTTP beklerken ses ve ekran donmaz. Veri `portMUX` kilidiyle paylaşılır. |
| **Düğme** | Kesmeyle (`IRAM_ATTR`) ve durum tablosuyla okunur; kontak sıçramaları yok sayılır, her tık tam bir adımdır. |
| **Ses potu** | I2S çalışırken ADC ara sıra sahte değer okur; ortanca süzgeç ve histerezis uygulanır. |
| **Ses çubukları** | Çözülen ses blokları hoparlöre gitmeden yakalanır, basit süzgeçlerle 8 banda ayrılır. |
| **Alarm ve uyku** | Ses seviyesi 30 saniyelik rampalarla açılır / kısılır. |
| **Kablosuz güncelleme** | ArduinoOTA, `min_spiffs.csv` bölüm tablosu (2 × 1,9 MB uygulama). Yeni sürüm diğer bölüme yazılır, başarılıysa ondan açılır. |
| **Türkçe karakterler** | Yayın başlıkları UTF-8 ya da ISO-8859-9 gelir, ikisi de çözülür. Deprem listesi Windows-1254'ten çevrilir. |
| **Kalıcı ayarlar** | NVS (`Preferences`): son istasyon, favoriler, son dinlenenler, ayarlar, alarm. |

### Fontlar
Dahili TFT fontlarında Türkçe harf yoktur. `tools/make_fonts.py`, `tools/fonts/` içindeki açık lisanslı fontlardan
(Noto Sans, Barlow Semi Condensed) TFT_eSPI "smooth font" biçiminde `src/fonts.h` dosyasını üretir:
```bash
pip install pillow
python tools/make_fonts.py
```

### Kütüphaneler
[ESP32-audioI2S](https://github.com/schreibfaul1/ESP32-audioI2S) 2.0.7 ·
[TFT_eSPI](https://github.com/Bodmer/TFT_eSPI) ·
[ArduinoJson](https://arduinojson.org/) ·
[DHT sensor library](https://github.com/adafruit/DHT-sensor-library)

---

## Proje yapısı

```
esp32-internet-radyo/
├── platformio.ini            # derleme ayarları, ekran pinleri, kütüphaneler, OTA
├── src/
│   ├── main.cpp              # radyonun tüm programı
│   └── fonts.h               # Türkçe harfli fontlar (make_fonts.py üretir)
├── include/
│   └── secrets.example.h     # Wi-Fi / OTA şablonu → secrets.h olarak kopyala
├── data/
│   └── stations.json         # istasyon listesi (LittleFS'e yüklenir)
├── tools/
│   ├── make_fonts.py         # TTF → fonts.h dönüştürücü
│   └── fonts/                # açık lisanslı TTF fontlar (SIL OFL)
├── docs/images/              # fotoğraflar ve devre şeması
└── CHANGELOG.md              # sürüm notları
```

---

## Sürümler

Ayrıntılar: [CHANGELOG.md](CHANGELOG.md) · [Releases](https://github.com/ta2cay/esp32-internet-radyo/releases)

- **v2.0.0** — 1.8" ST7735 ekran, deprem uyarısı, saat / alarm / uyku, bekleme ekranı, kablosuz güncelleme, yeni istasyon listesi
- **v1.0.0** — ilk sürüm (2.8" ILI9341 ekran, hava durumu)

v1'deki 2.8" ILI9341 ekranı kullanmak isteyenler **v1.0.0** sürümünü indirebilir.

### Yapılabilecekler
- [ ] Telefondan kumanda için web arayüzü
- [ ] Stereo çıkış (iki MAX98357A)

Öneri ve hata bildirimleri için **Issues** bölümünü kullanabilirsiniz.

---

## YouTube kanalı

<p align="center">
  <a href="https://www.youtube.com/@TA2CAY">
    <img src="https://img.shields.io/badge/▶_Videoyu_izle-YouTube_@TA2CAY-FF0000?style=for-the-badge&logo=youtube&logoColor=white" alt="YouTube @TA2CAY">
  </a>
</p>

Bu radyonun parça parça nasıl kurulduğunu, devre şemasını ve kodun yüklenmesini **YouTube kanalımda** anlattım:
**[youtube.com/@TA2CAY](https://www.youtube.com/@TA2CAY)**

Videoyu beğenip **abone olursanız** ve yorumlarda soru sorarsanız yeni projeler için çok destek olursunuz. 🙏

---

## Lisans

Kod **MIT** lisanslıdır, bkz. [LICENSE](LICENSE). Fontlar **SIL Open Font License 1.1** ile lisanslıdır (`tools/fonts/OFL-*.txt`).
İstasyon yayınlarının hakları ilgili radyo kuruluşlarına, deprem verisinin hakları Kandilli Rasathanesi'ne aittir.
Bu proje yalnızca herkese açık yayın adreslerini ve verileri kullanır.

---

## English summary

**ESP32 Internet Radio (v2).** A desktop web radio built on a single ESP32-WROOM-32 (no PSRAM). It streams MP3/AAC
(HTTP/HTTPS) to a **MAX98357A** I2S class-D amp and shows a clock, station card, now-playing text, an 8-band level
meter, volume and indoor temperature/humidity (DHT11) on a 1.8" ST7735 TFT. Turkish stations in five categories are
loaded from `data/stations.json` (LittleFS). One rotary encoder drives everything (turn = select, press = OK);
volume is a potentiometer.

New in v2: **earthquake list and alerts** from Kandilli Observatory (configurable magnitude threshold),
**alarm clock** (fades the radio in), **sleep timer** (fades out), a big-clock **standby screen**, and
**OTA updates** (`pio run -e netradio_ota -t upload`).

Build with PlatformIO: copy `include/secrets.example.h` to `include/secrets.h`, add your Wi-Fi and OTA password,
then run `pio run -t upload` and `pio run -t uploadfs`. HLS (`.m3u8`) streams are not supported without PSRAM.
Code: MIT. Fonts: SIL OFL 1.1.

🎬 Build video (Turkish): [youtube.com/@TA2CAY](https://www.youtube.com/@TA2CAY)
