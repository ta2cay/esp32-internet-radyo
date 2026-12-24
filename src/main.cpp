// İnternet radyosu: Wi-Fi → MP3/AAC yayını → MAX98357A (I2S) → 4Ω hoparlör
// İstasyonlar kategorilere ayrılmış olarak LittleFS'teki /stations.json'dan okunur
// (data/stations.json; yükle: pio run -t uploadfs). Dosya yoksa koddaki yedek liste çalar.
// Açılış: açılış ekranı (saat, tarih, iç sıcaklık/nem) → doğrudan menü; radyo kendiliğinden çalmaz
// (Ayarlar'da "Açılışta: Son istasyon" seçilirse çalar).
// Encoder tek kuralla çalışır: ÇEVİR = seç, BAS = tamam (uzun basma yok).
//   Çalarken: çevir = aynı kategoride istasyon değiştir (1 s durunca çalar), bas = menüyü aç.
//   Menü: ◀ Kapat, ★ Favoriye ekle/çıkar (çalan istasyon), Favoriler, Son Dinlenenler, kategoriler, Ayarlar.
//   (Henüz bir şey çalmadıysa Kapat ve Favoriye ekle satırları yoktur.)
//   İstasyon listesi: ilk satır ◀ Geri; istasyona basınca çalar ve menü kapanır.
//   Ayarlar: parlaklık, gece karartma, en yüksek ses, açılışta ne olacağı; basınca değer değişir.
//   Bir şey çalarken menüde 10 s işlem olmazsa kapanır.
// Pot (G35) sesi ayarlar. Seri port: 'n' sonraki, 'p' önceki, 'c' sonraki kategori, 'f' favori.
// 1.8" ST7735 128x160 ekran: saat/Wi-Fi, istasyon kartı, çalan şarkı + spektrum çubukları, ses,
// altta iç ortam kartı (DHT11, G26: oda sıcaklığı ve nem).
// v2.0 ile eklenenler:
//   Deprem: Kandilli son depremler listesi 2 dk'da bir çekilir; menüde "Son Depremler" (basınca ayrıntı),
//   Ayarlar'daki eşiği geçen ve son 30 dk'da olan deprem tam ekran kırmızı uyarı olarak çıkar.
//   Saat / Alarm menüsü: uyku zamanlayıcı (son 30 s ses kısılarak kapanır), alarm (sesi yavaşça açarak
//   son istasyonu çalar), radyoyu kapat → bekleme ekranı (büyük saat; basınca radyo açılır).
//   Kablosuz güncelleme (ArduinoOTA, ad "radyo"): pio run -e netradio_ota -t upload
// Fontlar src/fonts.h'de (tools/make_fonts.py üretir), Türkçe harf içerir.
// Son çalan istasyonun adresi NVS'te saklanır, açılışta oradan devam edilir.
// STATION_SCAN tanımlıysa açılışta her istasyon denenir ve çalışanlar raporlanır.
#include <algorithm>
#include <vector>
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoOTA.h>
#include <Audio.h>
#include <TFT_eSPI.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <Preferences.h>
#include <time.h>
#include <esp_system.h>
#include "soc/rtc_cntl_reg.h"
#include "secrets.h"
#include "fonts.h"

// Kablosuz yükleme şifresi; platformio.ini'deki [env:netradio_ota] --auth ile aynı olmalı.
// secrets.h'de OTA_PASS tanımlanırsa o kullanılır.
#ifndef OTA_PASS
#define OTA_PASS "radyo1234"
#endif

#define STATION_SCAN 0
#define USE_POT 1  // pot takılınca 1 yap; 0 iken ses VOL_FIXED'de sabit

namespace {
constexpr uint8_t I2S_BCLK = 14;
constexpr uint8_t I2S_LRC  = 13;
constexpr uint8_t I2S_DOUT = 25;  // MAX98357A DIN
constexpr uint8_t ENC_CLK  = 32;
constexpr uint8_t ENC_DT   = 33;
constexpr uint8_t ENC_SW   = 27;  // KY-040 düğmesi, basınca LOW
constexpr uint8_t POT      = 35;  // ADC1; Wi-Fi açıkken ADC2 pinleri okunamaz
constexpr uint8_t VOL_MAX  = 21;  // kütüphanenin üst sınırı
constexpr uint8_t VOL_FIXED = 10; // pot yokken orta seviye
constexpr uint8_t BL_CH    = 7;   // arka ışık PWM kanalı (TFT_BL = G4)
constexpr uint8_t DHT_PIN  = 26;  // DHT11 modülü (S ucu); modülde 10k pull-up var

constexpr char TZ_TR[] = "<+03>-3";  // Türkiye: sabit UTC+3
constexpr uint8_t NIGHT_FROM = 23, NIGHT_TO = 7, BL_DAY = 255, BL_NIGHT = 40;

struct Station { String name, url, city; };  // city: isteğe bağlı, kartta gösterilir
struct Category { String name; std::vector<Station> st; uint16_t color; };
std::vector<Category> cats;

// stations.json okunamazsa çalınacak liste
const char* const FALLBACK[][2] = {
  {"Power Türk",   "https://listen.powerapp.com.tr/powerturk/mpeg/icecast.audio"},
  {"Power FM",     "https://listen.powerapp.com.tr/powerfm/mpeg/icecast.audio"},
  {"Fenomen Türk", "https://live.radyofenomen.com/fenomenturk/128/icecast.audio"},
  {"Fenomen",      "https://live.radyofenomen.com/fenomen/128/icecast.audio"},
  {"Süper FM",     "https://playerservices.streamtheworld.com/api/livestream-redirect/SUPER_FM.mp3"},
  {"Metro FM",     "https://playerservices.streamtheworld.com/api/livestream-redirect/METRO_FM.mp3"},
  {"Joy Türk",     "https://playerservices.streamtheworld.com/api/livestream-redirect/JOY_TURK.mp3"},
  {"Virgin Radio", "https://playerservices.streamtheworld.com/api/livestream-redirect/VIRGIN_RADIO.mp3"},
  {"Slow Türk",    "https://radyo.duhnet.tv/slowturk"},
  {"Swiss Jazz",   "http://stream.srg-ssr.ch/m/rsj/mp3_128"},
};

// 0xRRGGBB → RGB565
constexpr uint16_t RGB(uint32_t c) { return ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F); }
constexpr uint16_t C_BG = RGB(0x0A0E14), C_PANEL = RGB(0x151B24), C_LINE = RGB(0x232B38),
                   C_TEXT = RGB(0xE9EDF2), C_MUTED = RGB(0x8592A6), C_DIM = RGB(0x3A4556),
                   C_WARN = RGB(0xFFC145), C_ERR = RGB(0xFF5C5C), C_OK = RGB(0x3DDC97);

// Kategori rengi adından: Rock kırmızı, Slow pembe, Haber mavi... Eşleşmeyen sıradaki renkten alır.
uint16_t colorFor(String name, int i) {
  static const struct { const char* key; uint32_t rgb; } MAP[] = {
    {"haber", 0x4DA3FF}, {"rock", 0xFF5A5F}, {"jazz", 0xA78BFA}, {"klasik", 0xA78BFA},
    {"arabesk", 0xFFB020}, {"slow", 0xF472B6}, {"spor", 0x34D399}, {"sanat", 0xFB923C},
    {"halk", 0xFB923C}, {"yabanc", 0x2DD4BF}, {"pop", 0x22D3EE},
  };
  static const uint32_t SPARE[] = {0x60A5FA, 0xF87171, 0xC084FC, 0xFBBF24, 0x4ADE80, 0xF472B6};
  name.toLowerCase();
  for (auto& m : MAP)
    if (name.indexOf(m.key) >= 0) return RGB(m.rgb);
  return RGB(SPARE[i % 6]);
}

// Biçim: {"categories":[{"name":"Haber","stations":[{"name":"..","url":".."}]}]}. Boş kategoriler atlanır.
void loadStations() {
  if (LittleFS.begin(false)) {
    File f = LittleFS.open("/stations.json", "r");
    JsonDocument doc;
    if (f && !deserializeJson(doc, f)) {
      for (JsonObject c : doc["categories"].as<JsonArray>()) {
        Category cat{c["name"] | "?", {}, 0};
        for (JsonObject s : c["stations"].as<JsonArray>())
          cat.st.push_back({s["name"] | "?", s["url"] | "", s["city"] | ""});
        if (!cat.st.empty()) cats.push_back(std::move(cat));
      }
    }
    f.close();
  }
  if (cats.empty()) {
    Serial.println("[liste] stations.json yok/bozuk, yedek liste kullaniliyor");
    Category c{"Radyo", {}, 0};
    for (auto& s : FALLBACK) c.st.push_back({s[0], s[1], ""});
    cats.push_back(std::move(c));
  }
  size_t total = 0;
  for (int i = 0; i < (int)cats.size(); i++) {
    cats[i].color = colorFor(cats[i].name, i);
    total += cats[i].st.size();
  }
  Serial.printf("[liste] %u kategori, %u istasyon\n", (unsigned)cats.size(), (unsigned)total);
}

Audio audio;
TFT_eSPI tft;
TFT_eSprite sprA(&tft), sprB(&tft);  // şarkı satırları; kayan yazı titremesin diye ekran dışında çizilir
Preferences prefs;
// Çalan istasyon (cat/idx), encoder'la seçilmiş ama henüz çalmayan (selCat/selIdx).
int cat = 0, idx = 0, selCat = 0, selIdx = 0;
std::vector<int> lastIdxOfCat;  // kategoriye dönünce en son seçilen istasyondan devam
volatile bool gotFormat = false;  // audio_info'da çözücü/BitRate görülünce yayın gerçekten çözülüyor demektir
volatile bool streamFailed = false;  // bağlantı hatası ya da HTTP 4xx/5xx; tarama beklemeden geçer

// Yayın durumu: bağlanıyor → çalıyor, ya da 15 s içinde çözülemezse/hata gelirse yok.
enum class Net { Connecting, Playing, Failed };
Net stream = Net::Connecting;
uint32_t playStarted = 0;
constexpr uint32_t CONNECT_TIMEOUT_MS = 15000;

// ---- Favoriler ve son dinlenenler ----
// NVS "favs" ve "recent": adresler '\n' ile ayrılmış (adresle saklanır, liste düzenlenince kaymaz).
// Son dinlenenlerde en yeni başta, en fazla RECENT_MAX kayıt.
constexpr int RECENT_MAX = 10;
String favs, recents;
bool isFav(const String& url) { return favs.indexOf(url + "\n") >= 0; }
void toggleFav(const String& url) {
  if (isFav(url)) favs.replace(url + "\n", "");
  else favs += url + "\n";
  prefs.putString("favs", favs);
}

void pushRecent(const String& url) {
  const String key = url + "\n";
  if (recents.startsWith(key)) return;  // zaten en üstte; NVS'e boşuna yazma
  recents.replace(key, "");
  recents = key + recents;
  int n = 0, pos = -1;
  while ((pos = recents.indexOf('\n', pos + 1)) >= 0)
    if (++n == RECENT_MAX) { recents.remove(pos + 1); break; }
  prefs.putString("recent", recents);
}

int countLines(const String& s) {
  int n = 0;
  for (char ch : s) n += ch == '\n';
  return n;
}

// ---- Ayarlar (NVS: s_bri, s_night, s_vcap, s_boot, s_quake, a_on, a_min) ----
constexpr uint8_t BRIGHT[] = {255, 190, 128, 64};
const char* const BRIGHT_TXT[] = {"%100", "%75", "%50", "%25"};
constexpr uint8_t VOL_CAPS[] = {21, 18, 15, 12};  // düşük tavan = amfi daha az akım çeker
constexpr float QUAKE_LVLS[] = {0, 3.5f, 4.0f, 4.5f, 5.0f};  // deprem uyarısı eşiği; 0 = kapalı
const char* const QUAKE_TXT[] = {"Kapalı", "3.5+", "4.0+", "4.5+", "5.0+"};
struct Settings {
  uint8_t bright = 0, volCap = 0, quakeLvl = 2;
  bool nightDim = true, bootPlay = false, alarmOn = false;
  uint16_t alarmMin = 7 * 60;  // alarm saati, gece yarısından beri dakika
} cfg;
enum { S_BACK, S_BRIGHT, S_NIGHT, S_VOLCAP, S_BOOT, S_QUAKE, S_IP, S_COUNT };
int volCap() { return VOL_CAPS[cfg.volCap]; }

void loadCfg() {
  cfg.bright = std::min<uint8_t>(prefs.getUChar("s_bri", 0), 3);
  cfg.volCap = std::min<uint8_t>(prefs.getUChar("s_vcap", 0), 3);
  cfg.nightDim = prefs.getBool("s_night", true);
  cfg.bootPlay = prefs.getBool("s_boot", false);
  cfg.quakeLvl = std::min<uint8_t>(prefs.getUChar("s_quake", 2), 4);
  cfg.alarmOn = prefs.getBool("a_on", false);
  cfg.alarmMin = std::min<uint16_t>(prefs.getUShort("a_min", 7 * 60), 24 * 60 - 1);
}
void saveCfg() {
  prefs.putUChar("s_bri", cfg.bright);
  prefs.putUChar("s_vcap", cfg.volCap);
  prefs.putBool("s_night", cfg.nightDim);
  prefs.putBool("s_boot", cfg.bootPlay);
  prefs.putUChar("s_quake", cfg.quakeLvl);
  prefs.putBool("a_on", cfg.alarmOn);
  prefs.putUShort("a_min", cfg.alarmMin);
}

// Bekleme (radyo kapalı, büyük saat) ve uyku zamanlayıcı
bool standby = false;
uint32_t sleepUntil = 0;  // millis; 0 = uyku zamanlayıcı kapalı
int sleepLeftMin() { return sleepUntil ? (int)((sleepUntil - millis() + 59999) / 60000) : 0; }

// Gündüz seçilen parlaklık; gece karartma açıksa 23–07 arası kısık. Beklemede daha da kısık.
void applyBacklight() {
  struct tm t;
  const bool night = cfg.nightDim && getLocalTime(&t, 0) && (t.tm_hour >= NIGHT_FROM || t.tm_hour < NIGHT_TO);
  uint8_t lvl = night ? std::min(BL_NIGHT, BRIGHT[cfg.bright]) : BRIGHT[cfg.bright];
  if (standby) lvl = night ? 10 : lvl / 3;
  ledcWrite(BL_CH, lvl);
}

const char* const DAYS[] = {"Pazar", "Pazartesi", "Salı", "Çarşamba", "Perşembe", "Cuma", "Cumartesi"};
const char* const MONTHS[] = {"Ocak", "Şubat", "Mart", "Nisan", "Mayıs", "Haziran", "Temmuz",
                              "Ağustos", "Eylül", "Ekim", "Kasım", "Aralık"};

// ---- İç ortam: DHT11 (core 0'da ayrı görev; okuma ~25 ms sürer, ses ve ekran etkilenmez) ----
// DHT11 en az 1 s aralık ister; 5 s'de bir okunur. 3 art arda hata olursa kart "Sensör yok" der.
struct Indoor { bool valid; bool failed; float t, rh; };
Indoor indoor = {false, false, NAN, NAN};
volatile uint32_t indoorVer = 0;
portMUX_TYPE inMux = portMUX_INITIALIZER_UNLOCKED;
DHT dht(DHT_PIN, DHT11);

void climateTask(void*) {
  uint8_t fails = 0;
  float lastT = NAN, lastH = NAN;
  dht.begin();
  vTaskDelay(pdMS_TO_TICKS(1500));  // sensör güç verildikten sonra ~1 s ister
  for (;;) {
    const float h = dht.readHumidity(), t = dht.readTemperature();
    if (isnan(h) || isnan(t)) {
      if (fails < 3 && ++fails == 3) {
        portENTER_CRITICAL(&inMux);
        indoor = Indoor{false, true, NAN, NAN};
        indoorVer++;
        portEXIT_CRITICAL(&inMux);
        lastT = lastH = NAN;
        Serial.println("[iklim] DHT11 okunamiyor");
      }
    } else {
      fails = 0;
      if (t != lastT || h != lastH) {
        lastT = t;
        lastH = h;
        portENTER_CRITICAL(&inMux);
        indoor = Indoor{true, false, t, h};
        indoorVer++;
        portEXIT_CRITICAL(&inMux);
        Serial.printf("[iklim] %.0f C  nem %.0f %%\n", t, h);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(5000));
  }
}

// ---- Deprem: Kandilli Rasathanesi son depremler listesi (core 0'da ayrı görev) ----
// Düz HTTP metin sayfası, en yeni deprem en üstte. Satır biçimi:
// "2026.12.24 08:25:06  38.2912   38.7797       16.7      -.-  1.3  -.-   KARSIYAKA-PUTURGE (MALATYA)   İlksel"
// Büyüklük: Mw varsa o, yoksa ML, yoksa MD. Listede Q_LIST_MIN ve üstü en yeni QMAX deprem tutulur.
constexpr char QUAKE_URL[] = "http://www.koeri.boun.edu.tr/scripts/lst0.asp";
constexpr int QMAX = 10;
constexpr float Q_LIST_MIN = 2.5f;
constexpr long Q_ALERT_AGE_S = 30 * 60;  // bundan eski deprem için uyarı çıkmaz
struct Quake { time_t when; float mag, depth; char place[48]; };
Quake qShared[QMAX];
int qSharedN = 0;
Quake qAlert;
volatile uint32_t quakeVer = 0, qAlertVer = 0;
volatile uint32_t qLastAlert = 0;  // son uyarı verilen depremin zamanı (NVS q_last)
portMUX_TYPE qMux = portMUX_INITIALIZER_UNLOCKED;
Quake qList[QMAX];  // ana döngünün kopyası (menü bunu çizer)
int qCount = 0;
bool qLoaded = false;

bool parseQuake(const char* l, Quake& q) {
  if (strlen(l) < 70 || !isdigit((uint8_t)l[0]) || l[4] != '.') return false;
  struct tm t = {};
  float lat, lon, dep;
  char md[8], ml[8], mw[8];
  int n = 0;
  if (sscanf(l, "%d.%d.%d %d:%d:%d %f %f %f %7s %7s %7s %n", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour,
             &t.tm_min, &t.tm_sec, &lat, &lon, &dep, md, ml, mw, &n) < 12 || !n)
    return false;
  t.tm_year -= 1900;
  t.tm_mon -= 1;
  t.tm_isdst = 0;
  q.when = mktime(&t);  // saatler Türkiye saati; TZ zaten UTC+3
  auto val = [](const char* s) { return s[0] == '-' ? NAN : (float)atof(s); };  // "-.-" = yok
  float m = val(mw);
  if (isnan(m)) m = val(ml);
  if (isnan(m)) m = val(md);
  if (isnan(m)) return false;
  q.mag = m;
  q.depth = dep;
  const char* p = l + n;
  const char* e = strstr(p, "  ");
  size_t len = e ? (size_t)(e - p) : strlen(p);
  while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;
  len = std::min(len, sizeof(q.place) - 1);
  memcpy(q.place, p, len);
  q.place[len] = 0;
  return true;
}

void quakeTask(void*) {
  static Quake list[QMAX];
  static char line[200];
  vTaskDelay(pdMS_TO_TICKS(5000));
  for (;;) {
    uint32_t wait = 60000;
    if (WiFi.status() == WL_CONNECTED && time(nullptr) > 1700000000) {
      WiFiClient client;
      HTTPClient http;
      http.setTimeout(8000);
      http.useHTTP10(true);  // chunked gelmesin, satırlar doğrudan okunsun
      if (http.begin(client, QUAKE_URL) && http.GET() == HTTP_CODE_OK) {
        WiFiClient* s = http.getStreamPtr();
        s->setTimeout(3000);
        int n = 0, lines = 0;
        const uint32_t t0 = millis();
        while (n < QMAX && lines < 700 && millis() - t0 < 20000 && (s->connected() || s->available())) {
          const size_t k = s->readBytesUntil('\n', line, sizeof(line) - 1);
          line[k] = 0;
          lines++;
          Quake q;
          if (parseQuake(line, q) && q.mag >= Q_LIST_MIN) list[n++] = q;
        }
        if (n) {
          portENTER_CRITICAL(&qMux);
          memcpy(qShared, list, n * sizeof(Quake));
          qSharedN = n;
          quakeVer++;
          portEXIT_CRITICAL(&qMux);
          wait = 120000;
          Serial.printf("[deprem] %d kayit, en yeni %.1f %s\n", n, list[0].mag, list[0].place);
          // Uyarı: eşiği geçen, son 30 dk içindeki, daha önce gösterilmemiş en yeni deprem
          const float thr = QUAKE_LVLS[cfg.quakeLvl];
          const time_t now = time(nullptr);
          for (int i = 0; thr > 0 && i < n; i++) {
            if ((long)(now - list[i].when) > Q_ALERT_AGE_S) break;
            if (list[i].mag >= thr && (uint32_t)list[i].when > qLastAlert + 60) {
              qLastAlert = (uint32_t)list[i].when;
              portENTER_CRITICAL(&qMux);
              qAlert = list[i];
              qAlertVer++;
              portEXIT_CRITICAL(&qMux);
              Serial.printf("[deprem] UYARI %.1f %s\n", list[i].mag, list[i].place);
              break;
            }
          }
        }
      } else {
        Serial.println("[deprem] alinamadi");
      }
      http.end();
    }
    vTaskDelay(pdMS_TO_TICKS(wait));
  }
}

uint16_t magColor(float m) { return m < 3 ? C_MUTED : m < 4 ? C_WARN : m < 5 ? RGB(0xFB923C) : C_ERR; }

void ageText(time_t when, char* buf, size_t n) {
  const long s = (long)(time(nullptr) - when);
  if (s < 60) snprintf(buf, n, "şimdi");
  else if (s < 3600) snprintf(buf, n, "%ld dk", s / 60);
  else if (s < 86400) snprintf(buf, n, "%ld sa", s / 3600);
  else snprintf(buf, n, "%ld gün", s / 86400);
}

// "KARSIYAKA-PUTURGE (MALATYA)" → a = "KARSIYAKA-PUTURGE", b = "MALATYA"
void splitPlace(const char* p, String& a, String& b) {
  const String s(p);
  const int i = s.indexOf(" (");
  if (i < 0) { a = s; b = ""; return; }
  a = s.substring(0, i);
  b = s.substring(i + 2);
  b.replace(")", "");
}

// Tam ekran deprem görünümü: uyarı (kırmızı) ya da listeden açılan ayrıntı
struct Overlay { bool active = false, alarm = false, drawn = false; Quake q; uint32_t until = 0; } ov;

// ---- Metin yardımcıları ----
// Fontta bulunan ASCII dışı harfler (tools/make_fonts.py TEXT ile aynı olmalı)
const char16_t EXTRA[] = u"ÇçĞğİıÖöŞşÜüÂâÎîÛûÉéÁáÀàÈèÄäËëÍíÑñÓóÚú°·–—‘’“”…";

bool inFont(uint32_t cp) {
  if (cp >= 0x20 && cp < 0x7F) return true;
  for (const char16_t* p = EXTRA; *p; p++)
    if (*p == cp) return true;
  return false;
}

void putUtf8(char*& o, const char* end, uint32_t cp) {
  if (cp < 0x80 && o + 1 <= end) *o++ = cp;
  else if (cp < 0x800 && o + 2 <= end) { *o++ = 0xC0 | (cp >> 6); *o++ = 0x80 | (cp & 0x3F); }
  else if (o + 3 <= end) { *o++ = 0xE0 | (cp >> 12); *o++ = 0x80 | ((cp >> 6) & 0x3F); *o++ = 0x80 | (cp & 0x3F); }
}

// Yayın başlıkları bazen UTF-8, bazen ISO-8859-9 (Türkçe Latin-5) geliyor; ikisi de çözülür.
// Fontta olmayan karakterler (emoji vb.) atlanır, yoksa ekranda kutu çıkar.
void cleanText(const char* in, char* out, size_t n) {
  char* o = out;
  const char* end = out + n - 1;
  const uint8_t* p = (const uint8_t*)in;
  while (*p) {
    uint32_t cp;
    if (*p < 0x80) {
      cp = *p++;
    } else if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
      cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
      p += 2;
    } else if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
      cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
      p += 3;
    } else if ((*p & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80) {
      p++;
      while ((*p & 0xC0) == 0x80) p++;
      continue;
    } else {
      cp = *p++;
      switch (cp) {  // Latin-5'in Latin-1'den farklı harfleri
        case 0xD0: cp = 0x11E; break; case 0xF0: cp = 0x11F; break;
        case 0xDD: cp = 0x130; break; case 0xFD: cp = 0x131; break;
        case 0xDE: cp = 0x15E; break; case 0xFE: cp = 0x15F; break;
      }
    }
    if (inFont(cp)) putUtf8(o, end, cp);
  }
  *o = 0;
}

// Genişliğe sığmayan metnin sonu "…" ile kesilir (yüklü fonta göre ölçülür).
String fitText(TFT_eSPI& d, String s, int maxW) {
  if (d.textWidth(s) <= maxW) return s;
  while (s.length() && d.textWidth(s + "…") > maxW) {
    int i = s.length() - 1;
    while (i > 0 && (s[i] & 0xC0) == 0x80) i--;  // UTF-8 karakterin başına git
    s.remove(i);
  }
  s.trim();
  return s + "…";
}

// ---- Ekran ----
// Dikey 128x160 (ST7735). Yalnızca değişen bölge yeniden çizilir; tam ekran çizim
// audio.loop()'u geciktirip sese takılma yapar. Her döngüde en fazla bir bölge çizilir.
// Ekran ters/yan görünürse TFT_ROT'u 0..3 arasında değiştir.
constexpr uint8_t TFT_ROT = 0;
constexpr int SW = 128, SH = 160;
constexpr int Y_STATION = 16, Y_SONG = 68, Y_VOL = 117, Y_CARDS = 131;
constexpr int SPR_W = 122, SPR_X = 3, SPR_A_Y = 82, SPR_B_Y = 100, SCROLL_GAP = 30;

const uint8_t* curFont = nullptr;
void useFont(const uint8_t* f) {
  if (curFont == f) return;
  tft.loadFont(f);  // önceki fontu kendisi bırakır
  curFont = f;
}

void text(const String& s, int x, int y, uint16_t fg, uint16_t bg, uint8_t datum = TL_DATUM) {
  tft.setTextColor(fg, bg);
  tft.setTextDatum(datum);
  tft.drawString(s, x, y);
}

char title[128] = "";
int shownVol = 0;

// ---- Spektrum çubukları (VU) ----
// Çözülen ses, kesim frekansları yarıya inen 7 alçak geçiren süzgeçle 8 banda ayrılır
// (~7 kHz, 2.8 kHz, 1.4 kHz ... 90 Hz). Süzgeçler tek kutuplu ve kaba ama göstermelik iş için yeterli.
// Örnekler audio_process_extern'de toplanır, ekran 50 ms'de bir ortalamayı çizer.
constexpr int VU_BANDS = 8;
int32_t vuLp[VU_BANDS - 1];
uint32_t vuAcc[VU_BANDS];
uint32_t vuN = 0;
float vuCeil[VU_BANDS], vuLevel[VU_BANDS], vuPeak[VU_BANDS];
int vuShownH[VU_BANDS], vuShownP[VU_BANDS];

void vuFeed(const int16_t* b, uint16_t frames, uint8_t ch) {
  for (uint16_t f = 0; f < frames; f++) {
    const int32_t x = (ch == 2 ? (b[2 * f] + b[2 * f + 1]) / 2 : b[f]) * 256;
    int32_t hi = x;
    for (int k = 0; k < VU_BANDS - 1; k++) {
      vuLp[k] += (x - vuLp[k]) >> (k + 1);
      vuAcc[VU_BANDS - 1 - k] += abs(hi - vuLp[k]) >> 8;  // bant k: bir önceki süzgeçle bu süzgeç arası
      hi = vuLp[k];
    }
    vuAcc[0] += abs(hi) >> 8;  // en kalın bant
  }
  vuN += frames;
}
// Menü: ana menü, bir listenin istasyonları ya da ayarlar; imleç listCursor.
// Ana menü satırları mainRows'ta: [Kapat, Favoriye ekle/çıkar,] Favoriler, Son Dinlenenler,
// ayırıcı çizgiden sonra kategoriler, en sonda Ayarlar. Köşeli parantezdekiler yalnız bir şey çalmışsa.
// İstasyon listesi: satır 0 Geri, sonra items; menuCat >= 0 gerçek kategori, LIST_FAV ya da LIST_RECENT.
// Saat / Alarm menüsü: Geri, Uyku zamanlayıcı, Alarm açık/kapalı, Alarm saati (bas → çevirerek ayarla), Radyoyu kapat.
// Son Depremler: satır 0 Geri, sonra qList; depreme basınca ayrıntı ekranı.
enum class Menu { None, Main, Stations, Settings, Clock, Quakes };
Menu menu = Menu::None;
constexpr int LIST_FAV = -1, LIST_RECENT = -2;
enum { C_BACK, C_SLEEP, C_ALARM, C_ATIME, C_OFF, C_COUNT };
bool editTime = false;  // alarm saati ayarlanıyor: çevir = ±5 dk, bas = tamam
enum MKind { MK_CLOSE, MK_FAVADD, MK_FAVS, MK_RECENT, MK_CAT, MK_QUAKES, MK_CLOCK, MK_SETTINGS };
struct MRow { MKind k; int c; };
std::vector<MRow> mainRows;
bool started = false;  // açılıştan beri bir istasyon çalındı mı; çalmadan önce menü kapanmaz
struct Ref { int c, i; };
std::vector<Ref> items;  // açık istasyon listesinin satırları (Geri hariç)
int menuCat = 0, listCursor = 0;
uint32_t listTouched = 0;

void buildMain() {
  mainRows.clear();
  if (started) {
    mainRows.push_back({MK_CLOSE, 0});
    mainRows.push_back({MK_FAVADD, 0});
  }
  mainRows.push_back({MK_FAVS, 0});
  mainRows.push_back({MK_RECENT, 0});
  for (int c = 0; c < (int)cats.size(); c++) mainRows.push_back({MK_CAT, c});
  mainRows.push_back({MK_QUAKES, 0});
  mainRows.push_back({MK_CLOCK, 0});
  mainRows.push_back({MK_SETTINGS, 0});
}
int mainRowOf(MKind k, int c = 0) {
  for (int i = 0; i < (int)mainRows.size(); i++)
    if (mainRows[i].k == k && (k != MK_CAT || mainRows[i].c == c)) return i;
  return 0;
}
int menuRows() {
  switch (menu) {
    case Menu::Main: return mainRows.size();
    case Menu::Settings: return S_COUNT;
    case Menu::Clock: return C_COUNT;
    case Menu::Quakes: return qCount + 1;
    default: return items.size() + 1;
  }
}

char toastMsg[40] = "";  // istasyon kartının bilgi satırında kısa süreli mesaj
uint32_t toastUntil = 0;
char info[40] = "";
int bufPct = -1, wifiLevel = -1, shownMinute = -1;

bool dStatus = true, dStation = true, dInfo = true, dSong = true, dVol = true,
     dWeather = true, dMenu = false;

int rssiLevel() {
  if (WiFi.status() != WL_CONNECTED) return 0;
  const int r = WiFi.RSSI();
  return r > -55 ? 4 : r > -65 ? 3 : r > -75 ? 2 : 1;
}

// Üst bar: solda saat, ortada tarih, sağda Wi-Fi çubukları; altında kategori renginde ince çizgi.
void drawStatus() {
  tft.fillRect(0, 0, SW, 14, C_BG);
  struct tm t;
  const bool synced = getLocalTime(&t, 0);
  char buf[32];
  useFont(F_BOLD);
  if (synced) snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  else strcpy(buf, "--:--");
  text(buf, 3, 0, C_TEXT, C_BG);
  if (synced) {  // kısa tarih: "30 Kasım"
    snprintf(buf, sizeof(buf), "%d %s", t.tm_mday, MONTHS[t.tm_mon]);
    useFont(F_SMALL);
    text(buf, 72, 0, C_MUTED, C_BG, TC_DATUM);
  }
  for (int i = 0; i < 4; i++) {  // Wi-Fi gücü
    const int h = 3 + i * 2, x = 111 + i * 4;
    const uint16_t c = wifiLevel == 0 ? C_ERR : i < wifiLevel ? C_TEXT : C_DIM;
    tft.fillRect(x, 11 - h, 3, h, c);
  }
  if (sleepUntil) {  // uyku zamanlayıcı açık: hilal
    tft.fillCircle(103, 6, 4, C_MUTED);
    tft.fillCircle(105, 4, 4, C_BG);
  }
  tft.fillRect(0, 13, SW, 1, cats[selCat].color);
}

void drawStar(int cx, int cy, int r, uint16_t c) {
  float px[10], py[10];
  for (int i = 0; i < 10; i++) {
    const float a = -PI / 2 + i * PI / 5, rr = i % 2 ? r * 0.45f : r;
    px[i] = cx + cosf(a) * rr;
    py[i] = cy + sinf(a) * rr;
  }
  for (int i = 0; i < 10; i++) {
    const int j = (i + 1) % 10;
    tft.fillTriangle(cx, cy, px[i], py[i], px[j], py[j], c);
  }
}

// İstasyon kartı: solda kategori renginde şerit, büyük ad; altında kategori, sıra ve şehir.
// Seçili istasyon henüz çalmıyorsa (encoder'la gezilirken) ad sarı gösterilir.
constexpr int CARD_X = 8;
void drawStation() {
  tft.fillRect(0, Y_STATION, SW, 36, C_BG);
  const Category& c = cats[selCat];
  const Station& s = c.st[selIdx];
  const bool preview = selCat != cat || selIdx != idx;
  tft.fillRect(2, Y_STATION + 2, 3, 48, c.color);
  useFont(F_NAME);
  const bool fav = isFav(s.url);
  text(fitText(tft, s.name, fav ? SW - CARD_X - 14 : SW - CARD_X - 2), CARD_X, Y_STATION + 1,
       preview ? C_WARN : C_TEXT, C_BG);
  if (fav) drawStar(SW - 6, Y_STATION + 9, 5, C_WARN);
  useFont(F_SMALL);
  char buf[12];
  snprintf(buf, sizeof(buf), "%d/%d", selIdx + 1, (int)c.st.size());
  const int nw = tft.textWidth(buf);
  text(buf, SW - 2, Y_STATION + 21, C_MUTED, C_BG, TR_DATUM);
  // kategori adı (kendi renginde), şehir varsa yanında
  String sub = c.name;
  if (s.city.length()) sub += " · " + s.city;
  text(fitText(tft, sub, SW - CARD_X - nw - 6), CARD_X, Y_STATION + 21, c.color, C_BG);
}

// Bilgi satırı: biçim · bit hızı solda, yayın tamponu çubuğu sağda.
void drawInfo() {
  tft.fillRect(CARD_X, Y_STATION + 36, SW - CARD_X, 15, C_BG);
  const bool preview = selCat != cat || selIdx != idx;
  useFont(F_SMALL);
  if (millis() < toastUntil) {
    text(fitText(tft, toastMsg, SW - CARD_X - 2), CARD_X, Y_STATION + 36, C_WARN, C_BG);
    return;
  }
  const char* s = preview ? "Seçiliyor…" : stream == Net::Connecting ? "Bağlanıyor…"
                : stream == Net::Failed ? "Yayın yok" : info;
  text(s, CARD_X, Y_STATION + 36, stream == Net::Failed && !preview ? C_ERR : C_MUTED, C_BG);
  if (!preview && stream == Net::Playing && bufPct >= 0) {
    constexpr int X = SW - 24, Y = Y_STATION + 42, W = 22, H = 4;
    const uint16_t c = bufPct >= 50 ? C_OK : bufPct >= 20 ? C_WARN : C_ERR;
    tft.fillRoundRect(X, Y, W, H, 2, C_LINE);
    tft.fillRoundRect(X, Y, std::max(H, W * bufPct / 100), H, 2, c);
  }
}

// ---- Şarkı alanı ----
// Başlık "Sanatçı - Şarkı" ise iki satıra bölünür; sığmayan satır kayar.
struct Line { char s[128]; uint16_t col; int w, off; uint32_t pauseUntil; };
Line lineA, lineB;
uint8_t dots = 0;

void setLine(Line& l, TFT_eSprite& spr, const char* s, uint16_t col) {
  strncpy(l.s, s, sizeof(l.s) - 1);
  l.s[sizeof(l.s) - 1] = 0;
  l.col = col;
  l.w = spr.textWidth(l.s);
  l.off = 0;
  l.pauseUntil = millis() + 2500;
}

void renderLine(Line& l, TFT_eSprite& spr, int y) {
  spr.fillSprite(C_BG);
  spr.setTextColor(l.col, C_BG);
  spr.setTextDatum(TL_DATUM);
  spr.drawString(l.s, -l.off, 1);
  if (l.w > SPR_W) spr.drawString(l.s, -l.off + l.w + SCROLL_GAP, 1);
  spr.pushSprite(SPR_X, y);
}

void updateSongLines() {
  if (stream == Net::Connecting) {
    char buf[24];
    snprintf(buf, sizeof(buf), "Bağlanıyor%.*s", dots % 4, "...");
    setLine(lineA, sprA, buf, C_MUTED);
    setLine(lineB, sprB, cats[cat].st[idx].name.c_str(), C_DIM);
  } else if (stream == Net::Failed) {
    setLine(lineA, sprA, "Yayın alınamıyor", C_ERR);
    setLine(lineB, sprB, "Başka bir istasyon seçin", C_MUTED);
  } else if (!title[0]) {
    setLine(lineA, sprA, cats[cat].st[idx].name.c_str(), C_TEXT);
    setLine(lineB, sprB, "Canlı yayın", C_MUTED);
  } else {
    char clean[128];
    cleanText(title, clean, sizeof(clean));
    char* dash = strstr(clean, " - ");
    if (dash) {
      *dash = 0;
      setLine(lineA, sprA, clean, C_TEXT);
      setLine(lineB, sprB, dash + 3, C_MUTED);
    } else {
      setLine(lineA, sprA, clean, C_TEXT);
      setLine(lineB, sprB, "", C_MUTED);
    }
  }
  dSong = true;
}

void drawSong() {
  tft.fillRect(0, Y_SONG, SW, Y_VOL - Y_SONG - 2, C_BG);
  useFont(F_BOLD);
  text(stream == Net::Playing ? "ŞİMDİ ÇALIYOR" : "YAYIN", 3, Y_SONG, cats[cat].color, C_BG);
  renderLine(lineA, sprA, SPR_A_Y);
  renderLine(lineB, sprB, SPR_B_Y);
  for (int i = 0; i < VU_BANDS; i++) vuShownH[i] = vuShownP[i] = -1;  // alan silindi, çubuklar baştan çizilsin
}

// "ŞİMDİ ÇALIYOR" yazısının sağında 8 çubuk; solda kalın, sağda ince sesler.
// Her bant kendi son tepe değerine göre ölçeklenir (yavaşça düşer), böylece tüm çubuklar hareketli kalır.
// Çubuklar hızlı yükselir, yavaş iner; üstte tepe çizgisi bir süre asılı kalır.
constexpr int VU_X = 94, VU_Y = Y_SONG + 1, VU_H = 10, VU_W = 3, VU_GAP = 1;
constexpr float VU_RANGE_DB = 30;
uint32_t lastVu = 0, lastVuData = 0;

void tickVu() {
  const uint32_t now = millis();
  if (menu != Menu::None || now - lastVu < 50) return;
  lastVu = now;
  const bool live = stream == Net::Playing;
  if (vuN) lastVuData = now;
  const bool fresh = live && vuN && now - lastVuData < 300;
  for (int i = 0; i < VU_BANDS; i++) {
    float target = 0;
    if (fresh) {
      const float avg = (float)vuAcc[i] / vuN;
      const float db = 20 * log10f(avg + 1);
      vuCeil[i] = std::max(db, vuCeil[i] - 0.08f);
      target = constrain((db - (vuCeil[i] - VU_RANGE_DB)) / VU_RANGE_DB, 0.0f, 1.0f);
    }
    vuLevel[i] = target > vuLevel[i] ? target : vuLevel[i] * 0.82f;
    vuPeak[i] = std::max(vuLevel[i], vuPeak[i] - 0.025f);
    vuAcc[i] = 0;
  }
  vuN = 0;
  if (!live) return;  // bağlanırken/yayın yokken alan boş kalır
  const uint16_t col = cats[cat].color;
  for (int i = 0; i < VU_BANDS; i++) {
    const int h = std::max(1, (int)(vuLevel[i] * VU_H + 0.5f));
    const int p = std::min(VU_H - 1, (int)(vuPeak[i] * VU_H + 0.5f));
    if (h == vuShownH[i] && p == vuShownP[i]) continue;
    vuShownH[i] = h;
    vuShownP[i] = p;
    const int x = VU_X + i * (VU_W + VU_GAP);
    tft.fillRect(x, VU_Y, VU_W, VU_H - h, C_BG);
    tft.fillRect(x, VU_Y + VU_H - h, VU_W, h, col);
    if (p > h + 1) tft.fillRect(x, VU_Y + VU_H - p - 1, VU_W, 1, C_TEXT);
  }
}

// Kayan yazı ve "Bağlanıyor..." animasyonu; başka çizim beklerken çalışmaz.
uint32_t lastAnim = 0;
void tickSong() {
  const uint32_t now = millis();
  if (menu != Menu::None) return;
  if (stream == Net::Connecting) {
    if (now - lastAnim < 400) return;
    lastAnim = now;
    dots++;
    char buf[24];
    snprintf(buf, sizeof(buf), "Bağlanıyor%.*s", dots % 4, "...");
    setLine(lineA, sprA, buf, C_MUTED);
    renderLine(lineA, sprA, SPR_A_Y);
    return;
  }
  if (now - lastAnim < 40) return;
  lastAnim = now;
  auto step = [&](Line& l, TFT_eSprite& spr, int y) {
    if (l.w <= SPR_W || now < l.pauseUntil) return;
    l.off += 2;
    if (l.off >= l.w + SCROLL_GAP) { l.off = 0; l.pauseUntil = now + 2500; }
    renderLine(l, spr, y);
  };
  step(lineA, sprA, SPR_A_Y);
  step(lineB, sprB, SPR_B_Y);
}

// Menü satırı: simge, yazı, sağda sayı. sel ise satır vurgu renginde dolu çizilir.
constexpr int MENU_ROW = 15;
enum Icon { IC_BACK, IC_STAR, IC_STAR_OFF, IC_CLOCK, IC_DOT, IC_PLAY, IC_GEAR, IC_WAVE, IC_BELL, IC_MOON, IC_POWER, IC_NONE };
void drawRow(int y, bool sel, uint16_t accent, Icon ic, const String& label, const String& right = "") {
  constexpr int ROW = MENU_ROW, CX = 8, CY = 7;
  const uint16_t bg = sel ? accent : C_BG, fg = sel ? C_BG : C_TEXT, ic_c = sel ? C_BG : accent;
  if (sel) tft.fillRoundRect(1, y, SW - 2, ROW, 4, accent);
  switch (ic) {
    case IC_BACK: tft.fillTriangle(CX + 3, y + CY - 4, CX + 3, y + CY + 4, CX - 3, y + CY, ic_c); break;
    case IC_STAR: drawStar(CX, y + CY, 5, ic_c); break;
    case IC_STAR_OFF: drawStar(CX, y + CY, 5, ic_c); tft.fillCircle(CX, y + CY, 1, bg); break;
    case IC_CLOCK:
      tft.drawCircle(CX, y + CY, 4, ic_c);
      tft.drawLine(CX, y + CY, CX, y + CY - 3, ic_c);
      tft.drawLine(CX, y + CY, CX + 2, y + CY, ic_c);
      break;
    case IC_DOT: tft.fillCircle(CX, y + CY, 3, ic_c); break;
    case IC_PLAY: tft.fillTriangle(CX - 3, y + CY - 4, CX - 3, y + CY + 4, CX + 4, y + CY, ic_c); break;
    case IC_GEAR:  // dişli: 8 diş, ortası delik
      for (int a = 0; a < 8; a++)
        tft.fillCircle(CX + cosf(a * PI / 4) * 4, y + CY + sinf(a * PI / 4) * 4, 1, ic_c);
      tft.fillCircle(CX, y + CY, 3, ic_c);
      tft.fillCircle(CX, y + CY, 1, bg);
      break;
    case IC_WAVE: {  // sismograf çizgisi
      const int xs[] = {CX - 6, CX - 3, CX - 1, CX + 1, CX + 3, CX + 6}, ys[] = {0, 0, -5, 5, 0, 0};
      for (int k = 0; k < 5; k++) tft.drawLine(xs[k], y + CY + ys[k], xs[k + 1], y + CY + ys[k + 1], ic_c);
      break;
    }
    case IC_BELL:
      tft.fillCircle(CX, y + CY - 1, 4, ic_c);
      tft.fillRect(CX - 4, y + CY - 1, 9, 4, ic_c);
      tft.fillRect(CX - 5, y + CY + 3, 11, 1, ic_c);
      tft.fillCircle(CX, y + CY + 5, 1, ic_c);
      break;
    case IC_MOON:
      tft.fillCircle(CX, y + CY, 5, ic_c);
      tft.fillCircle(CX + 3, y + CY - 2, 4, bg);
      break;
    case IC_POWER:
      tft.drawCircle(CX, y + CY + 1, 4, ic_c);
      tft.fillRect(CX - 1, y + CY - 5, 3, 5, bg);
      tft.drawFastVLine(CX, y + CY - 5, 6, ic_c);
      break;
    case IC_NONE: break;
  }
  const int rw = right.length() ? tft.textWidth(right) + 6 : 0;
  text(fitText(tft, label, SW - 20 - rw), 16, y + 1, fg, bg);
  if (rw) text(right, SW - 4, y + 1, sel ? C_BG : C_MUTED, bg, TR_DATUM);
}

String listTitle(int kind) {
  return kind == LIST_FAV ? String("Favoriler") : kind == LIST_RECENT ? String("Son Dinlenenler") : cats[kind].name;
}
uint16_t listColor(int kind) {
  return kind == LIST_FAV ? C_WARN : kind == LIST_RECENT ? C_MUTED : cats[kind].color;
}

void menuHeader(const String& title, uint16_t color, int pos, int n) {
  tft.fillRect(0, 15, SW, Y_VOL - 15 - 1, C_BG);
  useFont(F_SMALL);
  char buf[16];
  snprintf(buf, sizeof(buf), "%d/%d", pos + 1, n);
  const int nw = tft.textWidth(buf);
  text(buf, SW - 2, 16, C_MUTED, C_BG, TR_DATUM);
  useFont(F_BOLD);
  text(fitText(tft, title, SW - nw - 10), 3, 16, color, C_BG);
  useFont(F_SMALL);
  tft.drawFastHLine(0, 31, SW, C_LINE);
}

// Menü (ana menü, istasyon listesi ya da ayarlar); istasyon kartı ve şarkı alanının üstüne çizilir.
void drawMenu() {
  constexpr int Y0 = 34, ROW = MENU_ROW, ROWS = 5, SEP_GAP = 4;
  const bool isMain = menu == Menu::Main, isSet = menu == Menu::Settings, isClock = menu == Menu::Clock,
             isQuake = menu == Menu::Quakes;
  const int n = menuRows();
  const int top = std::max(0, std::min(listCursor - ROWS / 2, n - ROWS));
  const int firstCat = mainRowOf(MK_CAT, 0);
  const String title = isMain ? String("MENÜ") : isSet ? String("AYARLAR") : isClock ? String("SAAT / ALARM")
                     : isQuake ? String("SON DEPREMLER") : listTitle(menuCat);
  menuHeader(title, isQuake ? RGB(0xFB7185) : menu == Menu::Stations ? listColor(menuCat) : C_TEXT, listCursor, n);
  if (menu == Menu::Stations && items.empty())
    text(menuCat == LIST_FAV ? "Henüz favori yok" : "Henüz kayıt yok", SW / 2, 72, C_MUTED, C_BG, TC_DATUM);
  if (isQuake && !qCount)
    text(qLoaded ? "Kayıt yok" : "Veri bekleniyor…", SW / 2, 72, C_MUTED, C_BG, TC_DATUM);
  for (int r = 0; r < ROWS && top + r < n; r++) {
    const int i = top + r;
    // Ana menüde üst satırlar ile kategoriler arasında boşluk ve çizgi
    const int gap = isMain && firstCat > 0 && i >= firstCat && top < firstCat ? SEP_GAP : 0, y = Y0 + r * ROW + gap;
    if (gap && i == firstCat) tft.drawFastHLine(6, y - SEP_GAP / 2 - 1, SW - 12, C_DIM);
    const bool sel = i == listCursor;
    if (isMain) {
      const MRow& m = mainRows[i];
      switch (m.k) {
        case MK_CLOSE: drawRow(y, sel, C_MUTED, IC_BACK, "Kapat"); break;
        case MK_FAVADD: {
          const bool fav = isFav(cats[cat].st[idx].url);
          drawRow(y, sel, C_WARN, fav ? IC_STAR_OFF : IC_STAR, fav ? "Favoriden çıkar" : "Favoriye ekle");
          break;
        }
        case MK_FAVS: drawRow(y, sel, C_WARN, IC_STAR, "Favoriler", String(countLines(favs))); break;
        case MK_RECENT: drawRow(y, sel, C_MUTED, IC_CLOCK, "Son Dinlenenler", String(countLines(recents))); break;
        case MK_CAT:
          drawRow(y, sel, cats[m.c].color, started && m.c == cat ? IC_PLAY : IC_DOT, cats[m.c].name,
                  String(cats[m.c].st.size()));
          break;
        case MK_QUAKES: drawRow(y, sel, RGB(0xFB7185), IC_WAVE, "Son Depremler"); break;
        case MK_CLOCK: {
          char buf[8] = "";
          if (cfg.alarmOn) snprintf(buf, sizeof(buf), "%02d:%02d", cfg.alarmMin / 60, cfg.alarmMin % 60);
          drawRow(y, sel, RGB(0xA78BFA), IC_BELL, "Saat / Alarm", buf);
          break;
        }
        case MK_SETTINGS: drawRow(y, sel, C_MUTED, IC_GEAR, "Ayarlar"); break;
      }
    } else if (isClock) {
      char buf[12];
      switch (i) {
        case C_BACK: drawRow(y, sel, C_MUTED, IC_BACK, "Geri"); break;
        case C_SLEEP:
          if (sleepUntil) snprintf(buf, sizeof(buf), "%d dk", sleepLeftMin());
          else strcpy(buf, "Kapalı");
          drawRow(y, sel, RGB(0x60A5FA), IC_MOON, "Uyku", buf);
          break;
        case C_ALARM: drawRow(y, sel, RGB(0xA78BFA), IC_BELL, "Alarm", cfg.alarmOn ? "Açık" : "Kapalı"); break;
        case C_ATIME:
          snprintf(buf, sizeof(buf), "%02d:%02d", cfg.alarmMin / 60, cfg.alarmMin % 60);
          if (editTime) drawRow(y, true, C_WARN, IC_CLOCK, "Çevir:", buf);
          else drawRow(y, sel, RGB(0xA78BFA), IC_CLOCK, "Alarm saati", buf);
          break;
        case C_OFF: drawRow(y, sel, C_ERR, IC_POWER, "Radyoyu kapat"); break;
      }
    } else if (isQuake) {
      if (i == 0) {
        drawRow(y, sel, C_MUTED, IC_BACK, "Geri");
      } else {
        const Quake& q = qList[i - 1];
        String a, b;
        splitPlace(q.place, a, b);
        char mag[8], age[12];
        snprintf(mag, sizeof(mag), "%.1f ", q.mag);
        ageText(q.when, age, sizeof(age));
        drawRow(y, sel, magColor(q.mag), IC_DOT, String(mag) + (b.length() ? b : a), age);
      }
    } else if (isSet) {
      static const char* const VCAP_TXT[] = {"21", "18", "15", "12"};
      switch (i) {
        case S_BACK: drawRow(y, sel, C_MUTED, IC_BACK, "Geri"); break;
        case S_BRIGHT: drawRow(y, sel, RGB(0x22D3EE), IC_DOT, "Parlaklık", BRIGHT_TXT[cfg.bright]); break;
        case S_NIGHT: drawRow(y, sel, RGB(0xA78BFA), IC_DOT, "Gece karartma", cfg.nightDim ? "Açık" : "Kapalı"); break;
        case S_VOLCAP: drawRow(y, sel, C_OK, IC_DOT, "En yüksek ses", VCAP_TXT[cfg.volCap]); break;
        case S_BOOT: drawRow(y, sel, C_WARN, IC_DOT, "Açılışta", cfg.bootPlay ? "Son istasyon" : "Menü"); break;
        case S_QUAKE: drawRow(y, sel, RGB(0xFB7185), IC_WAVE, "Deprem uyarısı", QUAKE_TXT[cfg.quakeLvl]); break;
        case S_IP:
          drawRow(y, sel, C_MUTED, IC_DOT, "IP",
                  WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("Bağlı değil"));
          break;
      }
    } else if (i == 0) {
      drawRow(y, sel, C_MUTED, IC_BACK, "Geri");
    } else {
      const Ref& ref = items[i - 1];
      const Station& st = cats[ref.c].st[ref.i];
      const bool playing = started && ref.c == cat && ref.i == idx;
      const bool fav = isFav(st.url);  // fontta ★ yok; sağda yer ayrılıp yıldız çizilir
      drawRow(y, sel, cats[ref.c].color, playing ? IC_PLAY : menuCat < 0 ? IC_DOT : IC_NONE, st.name,
              fav ? "    " : "");
      if (fav) drawStar(SW - 8, y + 7, 5, sel ? C_BG : C_WARN);
    }
  }
}

void drawVol() {
  tft.fillRect(0, Y_VOL, SW, 13, C_BG);
  const uint16_t ic = shownVol ? C_MUTED : C_DIM;  // hoparlör simgesi
  tft.fillRect(3, Y_VOL + 4, 3, 5, ic);
  tft.fillTriangle(5, Y_VOL + 4, 9, Y_VOL + 1, 9, Y_VOL + 11, ic);
  tft.fillTriangle(5, Y_VOL + 4, 9, Y_VOL + 11, 5, Y_VOL + 8, ic);
  constexpr int X = 14, W = 92, H = 5;
  tft.fillRoundRect(X, Y_VOL + 4, W, H, 2, C_LINE);
  if (shownVol) tft.fillRoundRect(X, Y_VOL + 4, std::max(H, W * std::min(shownVol, volCap()) / volCap()), H, 2, cats[cat].color);
  useFont(F_BOLD);
  char buf[8];
  snprintf(buf, sizeof(buf), "%d", shownVol);
  text(buf, SW - 2, Y_VOL, C_TEXT, C_BG, TR_DATUM);
}

uint16_t tempColor(float t) {
  return t < 10 ? RGB(0x60A5FA) : t < 18 ? RGB(0x22D3EE) : t < 26 ? C_OK : t < 30 ? C_WARN : C_ERR;
}

void tempText(float t, char* buf, size_t n) {
  if (isnan(t)) strcpy(buf, "--");
  else snprintf(buf, n, "%.0f°", t);
  if (!strcmp(buf, "-0°")) strcpy(buf, "0°");
}

void drawCard(int x, const char* label, const char* value, uint16_t col, const String& sub) {
  constexpr int W = 111, H = 96;
  tft.fillRoundRect(x, Y_CARDS, W, H, 10, C_PANEL);
  useFont(F_BOLD);
  text(label, x + 10, Y_CARDS + 7, C_MUTED, C_PANEL);
  useFont(F_BIG);
  text(value, x + W / 2, Y_CARDS + 28, col, C_PANEL, TC_DATUM);
  useFont(F_SMALL);
  text(fitText(tft, sub, W - 10), x + W / 2, Y_CARDS + 72, C_MUTED, C_PANEL, TC_DATUM);
}

// Ev simgesi (iç ortam): çatı, gövde, kapı. (x, y) gövdenin üst ortası.
void drawHouse(int x, int y, uint16_t c) {
  tft.fillTriangle(x - 9, y, x + 9, y, x, y - 8, c);
  tft.fillRect(x - 6, y, 13, 9, c);
  tft.fillRect(x - 2, y + 4, 4, 5, C_PANEL);
}

// Nem simgesi: damla, içinde parlama.
void drawDrop(int cx, int cy, int r, uint16_t c) {
  tft.fillCircle(cx, cy, r, c);
  tft.fillTriangle(cx - r, cy - 2, cx + r, cy - 2, cx, cy - r * 2 - 4, c);
  tft.fillCircle(cx - r / 2 + 1, cy - 1, std::max(2, r / 4), RGB(0xBFDFFF));
}

// Alt kart (iç ortam, DHT11): solda ev simgesi, sıcaklık ve "İç ortam"; sağda damla ve nem.
void drawWeather() {
  portENTER_CRITICAL(&inMux);
  const Indoor o = indoor;
  portEXIT_CRITICAL(&inMux);
  constexpr int X = 1, W = SW - 2, H = SH - Y_CARDS - 1, Y = Y_CARDS, DIV = X + W - 34, HX = X + W - 17;
  tft.fillRoundRect(X, Y, W, H, 5, C_PANEL);
  if (!o.valid) {
    useFont(F_SMALL);
    text(o.failed ? "Sensör yok" : "Ölçülüyor…", SW / 2, Y + 8, o.failed ? C_ERR : C_MUTED, C_PANEL, TC_DATUM);
    return;
  }
  drawHouse(X + 14, Y + 13, RGB(0xC9D1DC));
  char buf[16];
  tempText(o.t, buf, sizeof(buf));
  useFont(F_MED);
  text(buf, X + 30, Y + 0, tempColor(o.t), C_PANEL);
  useFont(F_SMALL);
  text(fitText(tft, "İç ortam", DIV - X - 33), X + 30, Y + 15, C_MUTED, C_PANEL);
  tft.drawFastVLine(DIV, Y + 4, H - 8, C_LINE);
  drawDrop(HX, Y + 10, 3, RGB(0x4DA3FF));
  if (isnan(o.rh)) strcpy(buf, "--");
  else snprintf(buf, sizeof(buf), "%%%.0f", o.rh);
  text(buf, HX, Y + 15, C_TEXT, C_PANEL, TC_DATUM);
}

void updateDisplay() {
  if (dStatus) { dStatus = false; drawStatus(); return; }
  if (menu != Menu::None) {
    if (dMenu) { dMenu = false; drawMenu(); return; }
  } else {
    if (dStation) { dStation = false; drawStation(); return; }
    if (dInfo)    { dInfo = false;    drawInfo();    return; }
    if (dSong)    { dSong = false;    drawSong();    return; }
  }
  if (dVol)     { dVol = false;     drawVol();     return; }
  if (dWeather) { dWeather = false; drawWeather(); return; }
  tickSong();
  tickVu();
}

// Saniyede bir: dakika değişti mi, Wi-Fi gücü, yayın bilgisi/tampon, gece karartma; yeni hava verisi.
uint32_t lastTick = 0, shownIndoorVer = 0;
void tickStatus() {
  const uint32_t now = millis();
  if (toastUntil && now >= toastUntil) { toastUntil = 0; dInfo = true; }
  if (indoorVer != shownIndoorVer) { shownIndoorVer = indoorVer; dWeather = true; }
  if (now - lastTick < 1000) return;
  lastTick = now;
  struct tm t;
  if (getLocalTime(&t, 0) && t.tm_min != shownMinute) {
    shownMinute = t.tm_min;
    dStatus = true;
    applyBacklight();
  }
  const int lv = rssiLevel();
  if (lv != wifiLevel) { wifiLevel = lv; dStatus = true; }
  if (stream == Net::Playing) {
    char buf[sizeof(info)];
    const uint32_t br = audio.getBitRate();
    if (br) snprintf(buf, sizeof(buf), "%s · %u kbps", audio.getCodecname(), (unsigned)((br + 500) / 1000));
    else snprintf(buf, sizeof(buf), "%s", audio.getCodecname());
    const uint32_t filled = audio.inBufferFilled(), total = filled + audio.inBufferFree();
    const int pct = total ? (filled * 10 / total) * 10 : -1;  // 10'luk adımlar, gereksiz çizim olmasın
    if (strcmp(buf, info) || pct != bufPct) {
      strcpy(info, buf);
      bufPct = pct;
      dInfo = true;
    }
  }
}

int wrap(int v, int n) { return ((v % n) + n) % n; }

void setStream(Net s) {
  stream = s;
  dInfo = true;
  updateSongLines();
}

void play(int c, int i) {
  i = wrap(i, cats[c].st.size());
  if (!started) {
    started = true;
    buildMain();  // artık Kapat ve Favoriye ekle satırları da var
  }
  cat = selCat = c;
  idx = selIdx = i;
  lastIdxOfCat[c] = i;
  gotFormat = streamFailed = false;
  title[0] = 0;
  info[0] = 0;
  bufPct = -1;
  playStarted = millis();
  dStatus = dStation = dVol = true;
  setStream(Net::Connecting);
  // connecttohost birkaç saniye bloklar; "Bağlanıyor" önce ekrana çıksın
  if (menu == Menu::None && !ov.active && !standby)
    while (dStatus || dStation || dInfo || dSong) updateDisplay();
  const Station& s = cats[c].st[i];
  Serial.printf("[radyo] %s %d/%d %s\n", cats[c].name.c_str(), i + 1, (int)cats[c].st.size(), s.name.c_str());
  if (prefs.getString("url") != s.url) prefs.putString("url", s.url);
  pushRecent(s.url);
  if (!audio.connecttohost(s.url.c_str())) streamFailed = true;
}

// Wi-Fi yüzünden düşen yayın, Wi-Fi geri gelince kendiliğinden yeniden başlatılır.
bool failedNoWifi = false;
void pollStream() {
  if (!started || standby) return;
  const bool online = WiFi.status() == WL_CONNECTED;
  if (stream == Net::Connecting) {
    if (gotFormat) setStream(Net::Playing);
    else if (streamFailed || millis() - playStarted > CONNECT_TIMEOUT_MS) {
      failedNoWifi = !online;
      setStream(Net::Failed);
    }
  } else if (stream == Net::Playing && (streamFailed || !online)) {
    failedNoWifi = !online;
    setStream(Net::Failed);
  } else if (stream == Net::Failed && failedNoWifi && online) {
    Serial.println("[net] Wi-Fi geri geldi, yayin yeniden baslatiliyor");
    play(cat, idx);
  }
}

#if STATION_SCAN
void scan() {
  Serial.println("[tarama] istasyonlar deneniyor...");
  for (auto& c : cats)
    for (auto& s : c.st) {
      // Wi-Fi tarama sırasında kopabiliyor; o anki sonuç istasyonun değil ağın hatası, Wi-Fi gelince tekrar denenir
      bool wifiOk = false;
      for (int attempt = 0; attempt < 3 && !wifiOk; attempt++) {
        const uint32_t w = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - w < 60000) delay(200);
        gotFormat = streamFailed = false;
        audio.connecttohost(s.url.c_str());
        const uint32_t t0 = millis();  // streamtheworld iki SSL bağlantısı kurar, 8 s yetmiyor
        while (millis() - t0 < 15000 && !gotFormat && !streamFailed) audio.loop();
        wifiOk = WiFi.status() == WL_CONNECTED;
      }
      Serial.printf("[tarama] %-12s %-22s %s\n", c.name.c_str(), s.name.c_str(),
                    gotFormat ? "CALISIYOR" : wifiOk ? "yok" : "WIFI YOK");
    }
  Serial.println("[tarama] bitti");
}
#endif

// ---- Gezinme ----
// Seçim değişince hemen bağlanılmaz; encoder 1 s durursa seçilen çalar.
// Böylece hızlı çevirirken aradaki her yayına bağlanılmaz.
constexpr uint32_t PREVIEW_MS = 1000, MENU_TIMEOUT_MS = 10000;
uint32_t selMoved = 0;

void selectStation(int c, int i) {
  if (c != selCat) dStatus = true;  // üst çizgi kategori rengini alır
  selCat = c;
  selIdx = wrap(i, cats[c].st.size());
  selMoved = millis();
  dStation = dInfo = true;
}

// Menü açılınca yarım kalmış önizleme iptal edilir, yoksa menü kapanınca istenmeden çalar.
void cancelPreview() {
  if (selCat != cat || selIdx != idx) {
    selCat = cat;
    selIdx = idx;
    dStatus = dStation = dInfo = true;
  }
}

void openMain(int cursor) {
  cancelPreview();
  menu = Menu::Main;
  listCursor = cursor;
  listTouched = millis();
  dMenu = true;
}

bool findStation(const String& url, Ref& out) {
  for (int c = 0; c < (int)cats.size(); c++)
    for (int i = 0; i < (int)cats[c].st.size(); i++)
      if (cats[c].st[i].url == url) { out = {c, i}; return true; }
  return false;
}

void buildItems(int kind) {
  items.clear();
  if (kind >= 0) {
    for (int i = 0; i < (int)cats[kind].st.size(); i++) items.push_back({kind, i});
    return;
  }
  const String& src = kind == LIST_FAV ? favs : recents;
  int from = 0, nl;
  while ((nl = src.indexOf('\n', from)) >= 0) {
    Ref r;
    if (findStation(src.substring(from, nl), r)) items.push_back(r);  // listeden çıkarılmış istasyon atlanır
    from = nl + 1;
  }
}

// Liste çalan istasyondan açılır; çalan listede yoksa ilk istasyondan (satır 0 Geri).
void openStations(int kind) {
  menu = Menu::Stations;
  menuCat = kind;
  buildItems(kind);
  listCursor = items.empty() ? 0 : 1;
  for (int i = 0; i < (int)items.size(); i++)
    if (items[i].c == cat && items[i].i == idx) listCursor = i + 1;
  listTouched = millis();
  dMenu = true;
}

void openSettings() {
  menu = Menu::Settings;
  listCursor = S_BRIGHT;
  listTouched = millis();
  dMenu = true;
}

void openClock() {
  menu = Menu::Clock;
  listCursor = C_SLEEP;
  editTime = false;
  listTouched = millis();
  dMenu = true;
}

void openQuakes() {
  menu = Menu::Quakes;
  listCursor = qCount ? 1 : 0;
  listTouched = millis();
  dMenu = true;
}

int lastVol = -1;  // pot okumasının son seviyesi; -1 = yeniden hesapla
void changeSetting(int row) {
  switch (row) {
    case S_BRIGHT: cfg.bright = (cfg.bright + 1) % 4; applyBacklight(); break;
    case S_NIGHT: cfg.nightDim = !cfg.nightDim; applyBacklight(); break;
    case S_VOLCAP: cfg.volCap = (cfg.volCap + 1) % 4; lastVol = -1; break;  // pot yeni tavana göre okunur
    case S_BOOT: cfg.bootPlay = !cfg.bootPlay; break;
    case S_QUAKE: cfg.quakeLvl = (cfg.quakeLvl + 1) % 5; break;
    case S_IP: return;  // yalnız bilgi
  }
  saveCfg();
  dMenu = true;
}

// Uyku zamanlayıcı: her basışta Kapalı → 15 → 30 → 60 → 90 dk → Kapalı
constexpr int SLEEP_OPTS[] = {0, 15, 30, 60, 90};
int sleepOpt = 0;
void cycleSleep() {
  sleepOpt = (sleepOpt + 1) % 5;
  sleepUntil = SLEEP_OPTS[sleepOpt] ? millis() + SLEEP_OPTS[sleepOpt] * 60000UL : 0;
  if (sleepUntil == 0 && sleepOpt) sleepUntil = 1;
  Serial.printf("[uyku] %d dk\n", SLEEP_OPTS[sleepOpt]);
  dStatus = dMenu = true;
}

void enterStandby();
void openOverlay(const Quake& q, bool alarm);

void closeMenu() {
  if (editTime) { editTime = false; saveCfg(); }
  menu = Menu::None;
  tft.fillRect(0, 15, SW, Y_VOL - 15 - 1, C_BG);
  dStation = dInfo = dSong = true;
}

void toast(const char* msg) {
  strncpy(toastMsg, msg, sizeof(toastMsg) - 1);
  toastUntil = millis() + 2000;
  dInfo = true;
}

void favToggle(int c, int i) {
  const Station& s = cats[c].st[i];
  toggleFav(s.url);
  const bool on = isFav(s.url);
  Serial.printf("[favori] %s %s\n", s.name.c_str(), on ? "eklendi" : "cikarildi");
  toast(on ? "Favorilere eklendi" : "Favorilerden çıkarıldı");
  dStation = true;
}

void onTurn(int steps) {
  if (menu == Menu::None) {
    selectStation(selCat, selIdx + steps);
    return;
  }
  listTouched = millis();
  dMenu = true;
  if (menu == Menu::Clock && editTime) {
    cfg.alarmMin = wrap(cfg.alarmMin + steps * 5, 24 * 60);
    return;
  }
  listCursor = wrap(listCursor + steps, menuRows());
}

void nextCategory() {
  const int c = wrap(selCat + 1, cats.size());
  selectStation(c, lastIdxOfCat[c]);
}

void onPress() {
  static const char* const MENUS[] = {"calarken", "menu", "istasyonlar", "ayarlar", "saat", "depremler"};
  Serial.printf("[tus] bas (%s, satir %d)\n", MENUS[(int)menu], listCursor);
  listTouched = millis();
  switch (menu) {
    case Menu::None:
      openMain(mainRowOf(MK_CAT, cat));  // imleç çalan kategoride: bir bas daha = o kategorinin istasyonları
      break;
    case Menu::Main: {
      const MRow m = mainRows[listCursor];
      switch (m.k) {
        case MK_CLOSE: closeMenu(); break;
        case MK_FAVADD: closeMenu(); favToggle(cat, idx); break;
        case MK_FAVS: openStations(LIST_FAV); break;
        case MK_RECENT: openStations(LIST_RECENT); break;
        case MK_CAT: openStations(m.c); break;
        case MK_QUAKES: openQuakes(); break;
        case MK_CLOCK: openClock(); break;
        case MK_SETTINGS: openSettings(); break;
      }
      break;
    }
    case Menu::Clock:
      dMenu = true;
      switch (listCursor) {
        case C_BACK: openMain(mainRowOf(MK_CLOCK)); break;
        case C_SLEEP: cycleSleep(); break;
        case C_ALARM: cfg.alarmOn = !cfg.alarmOn; saveCfg(); break;
        case C_ATIME:
          editTime = !editTime;
          if (!editTime) {
            saveCfg();
            if (!cfg.alarmOn) { cfg.alarmOn = true; saveCfg(); }  // saat ayarlandıysa alarm açılır
          }
          break;
        case C_OFF: enterStandby(); break;
      }
      break;
    case Menu::Quakes:
      if (listCursor == 0) openMain(mainRowOf(MK_QUAKES));
      else openOverlay(qList[listCursor - 1], false);
      break;
    case Menu::Settings:
      if (listCursor == S_BACK) openMain(mainRowOf(MK_SETTINGS));
      else changeSetting(listCursor);
      break;
    case Menu::Stations:
      if (listCursor == 0) {
        openMain(menuCat == LIST_FAV ? mainRowOf(MK_FAVS) : menuCat == LIST_RECENT ? mainRowOf(MK_RECENT)
                                                                                     : mainRowOf(MK_CAT, menuCat));
      } else {
        const Ref r = items[listCursor - 1];
        closeMenu();
        play(r.c, r.i);
      }
      break;
  }
}

// Encoder kesmeyle okunur: istasyona bağlanırken (connecttohost birkaç saniye bloklar) çevirmeler kaybolmaz.
// Ben Buxton'ın tam adım durum tablosu: kontak sıçramalarını yok sayar, her tık tam olarak bir adım.
// Yön ters gelirse ENC_REVERSE'i değiştir.
constexpr bool ENC_REVERSE = false;
DRAM_ATTR const uint8_t ENC_TABLE[7][4] = {
  {0x0, 0x2, 0x4, 0x0}, {0x3, 0x0, 0x1, 0x10}, {0x3, 0x2, 0x0, 0x0}, {0x3, 0x2, 0x1, 0x0},
  {0x6, 0x0, 0x4, 0x0}, {0x6, 0x5, 0x0, 0x20}, {0x6, 0x5, 0x4, 0x0},
};
volatile uint8_t encState = 0;
volatile int encSteps = 0;
portMUX_TYPE encMux = portMUX_INITIALIZER_UNLOCKED;

void IRAM_ATTR encIsr() {
  const uint8_t pins = (digitalRead(ENC_DT) << 1) | digitalRead(ENC_CLK);
  portENTER_CRITICAL_ISR(&encMux);
  encState = ENC_TABLE[encState & 0x0F][pins];
  if (encState & 0x20) encSteps++;
  else if (encState & 0x10) encSteps--;
  portEXIT_CRITICAL_ISR(&encMux);
}

int takeSteps() {
  portENTER_CRITICAL(&encMux);
  const int n = encSteps;
  encSteps = 0;
  portEXIT_CRITICAL(&encMux);
  return n;
}

void pollEncoder() {
  const int n = takeSteps();
  if (n) onTurn(ENC_REVERSE ? -n : n);
}

// Düğme bırakınca bir "bas" sayılır (ne kadar basılı tutulduğu önemli değil).
constexpr uint32_t DEBOUNCE_MS = 25;
int swRaw = HIGH, swStable = HIGH;
uint32_t swChanged = 0;
bool pollButton() {
  const uint32_t now = millis();
  const int r = digitalRead(ENC_SW);
  if (r != swRaw) { swRaw = r; swChanged = now; }
  if (now - swChanged > DEBOUNCE_MS && swRaw != swStable) {
    swStable = swRaw;
    return swStable == HIGH;
  }
  return false;
}

void pollNavigation() {
  pollEncoder();
  if (pollButton()) onPress();
  if (menu != Menu::None) {
    if (started && millis() - listTouched > MENU_TIMEOUT_MS) closeMenu();
  } else if ((selCat != cat || selIdx != idx) && millis() - selMoved > PREVIEW_MS) {
    play(selCat, selIdx);
  }
}

// Pot: I2S çalışırken okumaların bir kısmı sahte geliyor (hem 0 hem 4095 görüldü).
// İki yöndeki sıçramayı da elemek için 15 okumanın ortancası, sonra son 5 değerin ortancası alınır.
// Seviye ancak ham değer mevcut seviyenin aralığından HYST kadar taşınca değişir; sınırda 10↔11 titremez.
// Potun tam turu 0..volCap() (Ayarlar → En yüksek ses) aralığına yayılır.
constexpr int VOL_HYST = 70;
// Uygulanan ses = pot seviyesi; alarmda 30 s'de yavaşça açılır, uyku zamanlayıcının son 30 s'sinde kısılır.
constexpr uint32_t RAMP_MS = 30000, FADE_MS = 30000;
uint32_t rampStart = 0;
int appliedVol = -1;
void applyVol() {
  if (lastVol < 0) return;
  int v = lastVol;
  const uint32_t now = millis();
  if (rampStart) {
    const uint32_t e = now - rampStart;
    if (e >= RAMP_MS) rampStart = 0;
    else v = std::min(v, 1 + (int)(lastVol * e / RAMP_MS));
  }
  if (sleepUntil) {
    const int32_t left = (int32_t)(sleepUntil - now);
    if (left < (int32_t)FADE_MS) v = v * std::max<int32_t>(0, left) / FADE_MS;
  }
  if (v == appliedVol) return;
  appliedVol = v;
  audio.setVolume(v);
  shownVol = v;
  dVol = true;
}

uint32_t lastPot = 0;
int hist[5] = {0}, histIdx = 0;
int median(int* v, int n) {
  std::sort(v, v + n);
  return v[n / 2];
}
void pollPot() {
  if (millis() - lastPot < 50) return;
  lastPot = millis();
  int s[15];
  for (int& r : s) r = analogRead(POT);
  hist[histIdx] = median(s, 15);
  histIdx = (histIdx + 1) % 5;
  int h[5];
  memcpy(h, hist, sizeof(h));
  const int raw = median(h, 5);
  const int cap = volCap(), step = 4096 / (cap + 1);
  if (lastVol >= 0 && raw >= lastVol * step - VOL_HYST && raw < (lastVol + 1) * step + VOL_HYST) return;
  const int vol = std::min(raw / step, cap);
  if (vol == lastVol) return;
  lastVol = vol;
  applyVol();
  Serial.printf("[ses] %d/%d\n", vol, cap);
}

// ---- Açılış ekranı ----
// Üstte TA2CAY, ortada büyük saat ve tarih, altta durum satırı ve iç sıcaklık / nem kartları.
// Wi-Fi bağlanırken ve saat alınırken görünür; hazır olunca 4 s daha kalır (düğmeye basınca geçer).
void splashTop() {
  tft.fillScreen(C_BG);
  useFont(F_SMALL);
  text("İNTERNET RADYOSU", SW / 2, 2, C_MUTED, C_BG, TC_DATUM);
  useFont(F_NAME);
  text("TA2CAY", SW / 2, 16, C_TEXT, C_BG, TC_DATUM);
  tft.fillRoundRect(SW / 2 - 16, 38, 32, 2, 1, RGB(0x22D3EE));
}

int splashMinute = -2;
void splashClock() {
  struct tm t;
  const bool ok = getLocalTime(&t, 0);
  const int m = ok ? t.tm_min : -1;
  if (m == splashMinute) return;
  splashMinute = m;
  tft.fillRect(0, 42, SW, 66, C_BG);
  char buf[32];
  useFont(F_BIG);
  if (ok) snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  else strcpy(buf, "--:--");
  text(buf, SW / 2, 45, ok ? C_TEXT : C_DIM, C_BG, TC_DATUM);
  if (!ok) return;
  useFont(F_SMALL);
  snprintf(buf, sizeof(buf), "%d %s %d", t.tm_mday, MONTHS[t.tm_mon], t.tm_year + 1900);
  text(buf, SW / 2, 78, C_TEXT, C_BG, TC_DATUM);
  text(DAYS[t.tm_wday], SW / 2, 92, C_MUTED, C_BG, TC_DATUM);
}

void splashStatus(const char* s, uint16_t dot) {
  tft.fillRect(0, 110, SW, 16, C_BG);
  useFont(F_SMALL);
  const int x = (SW - tft.textWidth(s)) / 2 + 4;
  tft.fillCircle(x - 7, 117, 2, dot);
  text(s, x, 110, C_MUTED, C_BG);
}

// Açılış ekranında beklerken saat ve iç ortam kartı güncellenir. Düğmeye basılırsa true döner.
uint32_t splashInVer = 0;
bool splashIdle(uint32_t ms) {
  const uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    if (indoorVer != splashInVer) { splashInVer = indoorVer; drawWeather(); }
    splashClock();
    if (pollButton()) return true;
    delay(20);
  }
  return false;
}

void splash() {
  splashTop();
  splashClock();
  drawWeather();
  xTaskCreatePinnedToCore(climateTask, "iklim", 3072, nullptr, 1, nullptr, 0);
  splashStatus("Wi-Fi bağlanıyor…", C_WARN);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("[net] baglaniyor");
  for (int i = 0; i < 120 && WiFi.status() != WL_CONNECTED; i++) {
    splashIdle(250);
    Serial.print('.');
  }
  const bool online = WiFi.status() == WL_CONNECTED;
  Serial.println(online ? " tamam" : " BASARISIZ");
  if (!online) {  // modem kapalı mı, ağ görünüyor mu?
    Serial.printf("[net] durum kodu %d\n", WiFi.status());
    const int n = WiFi.scanNetworks();
    for (int i = 0; i < n; i++)
      Serial.printf("[net] ag: %s  %d dBm  kanal %d\n", WiFi.SSID(i).c_str(), WiFi.RSSI(i), WiFi.channel(i));
  }
  configTzTime(TZ_TR, "pool.ntp.org", "time.google.com");
  xTaskCreatePinnedToCore(quakeTask, "deprem", 6144, nullptr, 1, nullptr, 0);
  if (online) {
    splashStatus("Saat alınıyor…", C_WARN);
    struct tm t;
    for (int i = 0; i < 40 && !getLocalTime(&t, 0); i++) splashIdle(200);
  }
  applyBacklight();
  splashStatus(online ? "Hazır" : "Wi-Fi yok", online ? C_OK : C_ERR);
  // İlk ölçüm gelsin (en çok 8 s), sonra en az 4 s görünsün
  const uint32_t t0 = millis();
  while (indoorVer == 0 && millis() - t0 < 8000)
    if (splashIdle(100)) return;
  splashIdle(4000);
}

// ---- Bekleme ekranı (radyo kapalı) ----
// Açılış ekranının düzeni: TA2CAY, büyük saat, tarih, alarm satırı, iç ortam kartı. Bas = radyo açılır.
bool standbyDirty = false;
uint32_t standbyInVer = 0;

void standbyLine() {
  char buf[24];
  if (cfg.alarmOn) snprintf(buf, sizeof(buf), "Alarm %02d:%02d", cfg.alarmMin / 60, cfg.alarmMin % 60);
  else strcpy(buf, "Bas: radyoyu aç");
  splashStatus(buf, cfg.alarmOn ? C_WARN : C_DIM);
}

void enterStandby() {
  Serial.println("[uyku] radyo kapatildi, bekleme ekrani");
  audio.stopSong();
  if (editTime) { editTime = false; saveCfg(); }
  menu = Menu::None;
  sleepUntil = 0;
  sleepOpt = 0;
  rampStart = 0;
  standby = standbyDirty = true;
  applyBacklight();
}

void leaveStandby() {
  standby = false;
  appliedVol = -1;  // uyku sonunda ses 0'a inmişti
  applyVol();
  applyBacklight();
  tft.fillScreen(C_BG);
  dStatus = dVol = dWeather = true;
  if (started) play(cat, idx);
  else openMain(mainRowOf(MK_CAT, cat));
}

void pollStandby() {
  if (standbyDirty) {
    standbyDirty = false;
    splashTop();
    splashMinute = -2;
    splashClock();
    standbyLine();
    drawWeather();
    standbyInVer = indoorVer;
    return;
  }
  splashClock();
  if (indoorVer != standbyInVer) { standbyInVer = indoorVer; drawWeather(); }
  takeSteps();  // beklemede çevirmenin işi yok
  if (pollButton()) leaveStandby();
}

// ---- Deprem ekranı ----
void openOverlay(const Quake& q, bool alarm) {
  ov.active = true;
  ov.alarm = alarm;
  ov.drawn = false;
  ov.q = q;
  ov.until = alarm ? millis() + 60000 : 0;  // uyarı 1 dk sonra kendiliğinden kapanır
}

void drawQuakeScreen() {
  const Quake& q = ov.q;
  if (ov.alarm) ledcWrite(BL_CH, 255);
  tft.fillScreen(C_BG);
  const uint16_t head = ov.alarm ? C_ERR : C_PANEL;
  tft.fillRect(0, 0, SW, 18, head);
  useFont(F_BOLD);
  text(ov.alarm ? "DEPREM!" : "DEPREM", SW / 2, 3, ov.alarm ? C_TEXT : RGB(0xFB7185), head, TC_DATUM);
  char buf[40];
  snprintf(buf, sizeof(buf), "%.1f", q.mag);
  useFont(F_BIG);
  text(buf, SW / 2, 24, magColor(q.mag), C_BG, TC_DATUM);
  String a, b;
  splitPlace(q.place, a, b);
  useFont(F_BOLD);
  text(fitText(tft, a, SW - 6), SW / 2, 60, C_TEXT, C_BG, TC_DATUM);
  useFont(F_SMALL);
  if (b.length()) text(fitText(tft, b, SW - 6), SW / 2, 76, C_MUTED, C_BG, TC_DATUM);
  struct tm t;
  localtime_r(&q.when, &t);
  snprintf(buf, sizeof(buf), "%02d:%02d · %d %s", t.tm_hour, t.tm_min, t.tm_mday, MONTHS[t.tm_mon]);
  text(buf, SW / 2, 96, C_TEXT, C_BG, TC_DATUM);
  snprintf(buf, sizeof(buf), "Derinlik %.0f km", q.depth);
  text(buf, SW / 2, 111, C_MUTED, C_BG, TC_DATUM);
  char age[16];
  ageText(q.when, age, sizeof(age));
  if (strcmp(age, "şimdi")) strcat(age, " önce");
  text(age, SW / 2, 126, C_WARN, C_BG, TC_DATUM);
  tft.drawFastHLine(0, 144, SW, C_LINE);
  text("Kandilli · Bas: kapat", SW / 2, 147, C_DIM, C_BG, TC_DATUM);
}

void closeOverlay() {
  ov.active = false;
  applyBacklight();
  tft.fillScreen(C_BG);
  if (standby) { standbyDirty = true; return; }
  dStatus = dVol = dWeather = true;
  if (menu != Menu::None) {
    dMenu = true;
    listTouched = millis();
  } else {
    dStation = dInfo = dSong = true;
  }
}

void pollOverlay() {
  if (!ov.drawn) { ov.drawn = true; drawQuakeScreen(); return; }
  takeSteps();
  if (pollButton() || (ov.until && (int32_t)(millis() - ov.until) >= 0)) closeOverlay();
}

// ---- Alarm, uyku zamanlayıcı, gelen deprem verisi ----
int alarmDay = -1;  // alarmın bugün çaldığı gün (yılın günü)
uint32_t lastTimerTick = 0, shownQuakeVer = 0, shownAlertVer = 0;
int shownSleepMin = -1;

void fireAlarm() {
  Serial.println("[alarm] caliyor");
  if (ov.active) closeOverlay();
  const bool playing = started && !standby && stream != Net::Failed;
  if (standby) {
    standby = false;
    applyBacklight();
    tft.fillScreen(C_BG);
    dStatus = dVol = dWeather = true;
  }
  if (menu != Menu::None) closeMenu();
  if (!playing) {
    rampStart = millis();
    appliedVol = -1;
    applyVol();
    play(cat, idx);
  }
  toast("Günaydın! Alarm");
}

void tickTimers() {
  if (quakeVer != shownQuakeVer) {
    portENTER_CRITICAL(&qMux);
    memcpy(qList, qShared, sizeof(qList));
    qCount = qSharedN;
    shownQuakeVer = quakeVer;
    portEXIT_CRITICAL(&qMux);
    qLoaded = true;
    if (menu == Menu::Quakes) {
      listCursor = std::min(listCursor, qCount);
      dMenu = true;
    }
  }
  if (qAlertVer != shownAlertVer) {
    Quake q;
    portENTER_CRITICAL(&qMux);
    q = qAlert;
    shownAlertVer = qAlertVer;
    portEXIT_CRITICAL(&qMux);
    prefs.putULong("q_last", (uint32_t)q.when);
    openOverlay(q, true);
  }
  const uint32_t now = millis();
  if (now - lastTimerTick < 1000) return;
  lastTimerTick = now;
  applyVol();
  if (sleepUntil && (int32_t)(now - sleepUntil) >= 0) {
    if (ov.active) closeOverlay();
    enterStandby();
  } else if (sleepUntil && menu == Menu::Clock && sleepLeftMin() != shownSleepMin) {
    shownSleepMin = sleepLeftMin();
    dMenu = true;
  }
  struct tm t;
  if (cfg.alarmOn && getLocalTime(&t, 0) && t.tm_hour * 60 + t.tm_min == cfg.alarmMin && t.tm_yday != alarmDay) {
    alarmDay = t.tm_yday;
    fireAlarm();
  }
}

// ---- Kablosuz güncelleme (OTA) ----
// Wi-Fi bağlanınca başlar. Bilgisayardan: pio run -e netradio_ota -t upload (istasyon listesi: -t uploadfs).
// Yükleme başlayınca yayın durur, ekranda ilerleme çubuğu çıkar, bitince cihaz yeniden başlar.
bool otaStarted = false;
int otaPct = -1;

void otaMessage(const char* msg, uint16_t col) {
  tft.fillRect(0, 100, SW, 16, C_BG);
  useFont(F_SMALL);
  text(msg, SW / 2, 100, col, C_BG, TC_DATUM);
}

void startOta() {
  ArduinoOTA.setHostname("radyo");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([] {
    Serial.println("[ota] basladi");
    audio.stopSong();
    ledcWrite(BL_CH, 255);
    tft.fillScreen(C_BG);
    useFont(F_BOLD);
    text("GÜNCELLEME", SW / 2, 30, C_TEXT, C_BG, TC_DATUM);
    useFont(F_SMALL);
    text("Wi-Fi ile yükleniyor", SW / 2, 48, C_MUTED, C_BG, TC_DATUM);
    text("Gücü kesmeyin", SW / 2, 130, C_WARN, C_BG, TC_DATUM);
    tft.drawRoundRect(10, 80, SW - 20, 12, 5, C_LINE);
    otaPct = -1;
  });
  ArduinoOTA.onProgress([](unsigned int p, unsigned int total) {
    const int pct = total ? (int)((uint64_t)p * 100 / total) : 0;
    if (pct == otaPct) return;
    otaPct = pct;
    tft.fillRoundRect(12, 82, std::max(4, (SW - 24) * pct / 100), 8, 3, C_OK);
    char buf[8];
    snprintf(buf, sizeof(buf), "%%%d", pct);
    otaMessage(buf, C_TEXT);
  });
  ArduinoOTA.onEnd([] {
    Serial.println("[ota] bitti, yeniden baslatiliyor");
    otaMessage("Tamam, yeniden başlıyor", C_OK);
  });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("[ota] hata %u\n", (unsigned)e);
    otaMessage("Güncelleme hatası", C_ERR);
    delay(2000);
    ESP.restart();
  });
  ArduinoOTA.begin();
  otaStarted = true;
  Serial.printf("[ota] hazir: radyo.local  %s\n", WiFi.localIP().toString().c_str());
}
}  // namespace

void setup() {
  // Hoparlör akım darbesinde zayıf USB yüzünden brownout reseti olmasın
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);
  Serial.begin(115200);
  // Kendiliğinden yeniden başlıyorsa sebebi: 1 güç verildi, 3 yazılım, 4 çökme (panik), 5/6/7 bekçi köpeği, 9 brownout
  Serial.printf("[acilis] reset sebebi: %d\n", (int)esp_reset_reason());
  pinMode(ENC_CLK, INPUT_PULLUP);
  pinMode(ENC_DT, INPUT_PULLUP);
  pinMode(ENC_SW, INPUT_PULLUP);  // KY-040'ın SW pull-up'ı çoğu kartta takılı değil
  attachInterrupt(ENC_CLK, encIsr, CHANGE);
  attachInterrupt(ENC_DT, encIsr, CHANGE);
  loadStations();
  lastIdxOfCat.assign(cats.size(), 0);
  prefs.begin("radio");
  favs = prefs.getString("favs");
  recents = prefs.getString("recent");
  for (const char* k : {"sday", "ssec", "ssong"}) if (prefs.isKey(k)) prefs.remove(k);  // dinleme sayacı kaldırıldı
  for (const char* k : {"tone0", "tone1", "tone2"}) if (prefs.isKey(k)) prefs.remove(k);  // ton ayarı kaldırıldı; eski kayıtları sil
  loadCfg();
  qLastAlert = prefs.getULong("q_last", 0);  // yeniden açılınca aynı deprem için tekrar uyarı çıkmasın
  // Liste düzenlenince sıra kayar; son istasyon adresiyle aranır, bulunamazsa ilk istasyon
  const String last = prefs.getString("url");
  bool lastFound = false;
  for (int c = 0; c < (int)cats.size(); c++)
    for (int i = 0; i < (int)cats[c].st.size(); i++)
      if (cats[c].st[i].url == last) { cat = selCat = c; idx = selIdx = i; lastFound = true; }

  tft.init();
  tft.setRotation(TFT_ROT);  // dikey 128x160
  tft.setTextWrap(false, false);
  ledcSetup(BL_CH, 5000, 8);
  ledcAttachPin(TFT_BL, BL_CH);
  ledcWrite(BL_CH, BRIGHT[cfg.bright]);
  // Şarkı satırı sprite'ları RAM parçalanmadan önce, en başta ayrılır (~8 KB)
  sprA.createSprite(SPR_W, 18);
  sprA.loadFont(F_MED);
  sprA.setTextWrap(false, false);
  sprB.createSprite(SPR_W, 16);
  sprB.loadFont(F_SMALL);
  sprB.setTextWrap(false, false);

  splash();

  audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
#if USE_POT
  pollPot();  // açılışta potun konumundan başla
#else
  audio.setVolume(VOL_FIXED);
  shownVol = VOL_FIXED;
#endif
  tft.fillScreen(C_BG);
#if STATION_SCAN
  scan();
#endif
  dStatus = dVol = dWeather = true;
  portENTER_CRITICAL(&encMux);
  encSteps = 0;  // açılış ekranındaki çevirmeler menüyü kaydırmasın
  portEXIT_CRITICAL(&encMux);
  buildMain();
  if (cfg.bootPlay && lastFound) play(cat, idx);
  else openMain(mainRowOf(MK_CAT, cat));  // imleç son dinlenen kategoride
  Serial.printf("[bellek] bos heap: %u\n", ESP.getFreeHeap());
}

void loop() {
  audio.loop();
  if (otaStarted) ArduinoOTA.handle();
  else if (WiFi.status() == WL_CONNECTED) startOta();
  tickTimers();
  if (ov.active) {
    pollOverlay();
  } else if (standby) {
    pollStandby();
  } else {
    pollNavigation();
    updateDisplay();
  }
#if USE_POT
  pollPot();
#endif
  pollStream();
  tickStatus();
  if (Serial.available()) {
    const char c = Serial.read();
    if (c == 'n') play(cat, idx + 1);
    if (c == 'p') play(cat, idx - 1);
    if (c == 'c') nextCategory();
    if (c == 'f') {
      favToggle(cat, idx);
    }
  }
}

void audio_info(const char* info) {
  if (strstr(info, "BitRate") || strstr(info, "SampleRate") || strstr(info, "Decoder has been initialized"))
    gotFormat = true;
  if (strstr(info, "failed")) streamFailed = true;
  Serial.printf("[audio] %s\n", info);
}
void audio_showstreamtitle(const char* info) {
  Serial.printf("[calan] %s\n", info);
  if (!strncmp(info, "HTTP/", 5)) {  // kütüphane hata yanıtını (403 Forbidden vb.) başlık olarak bildiriyor
    streamFailed = true;
    return;
  }
  strncpy(title, info, sizeof(title) - 1);
  title[sizeof(title) - 1] = 0;
  if (stream == Net::Playing) updateSongLines();
}
// Çözülen her ses bloğu hoparlöre gitmeden önce buradan geçer; spektrum çubukları için toplanır.
void audio_process_extern(int16_t* buff, uint16_t len, bool* continueI2S) {
  *continueI2S = true;
  vuFeed(buff, len, audio.getChannels());
}
