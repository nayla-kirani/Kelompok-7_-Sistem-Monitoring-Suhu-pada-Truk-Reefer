// =========================================================================
// [1] LIBRARY & KONFIGURASI JARINGAN / MQTT
// =========================================================================
#include <WiFi.h>
#include <PubSubClient.h>
#include "DHTesp.h"
#include "driver/gpio.h"

const char* ssid          = "asa";                                 // Nama Wi-Fi
const char* password      = "12345789";                            // Password Wi-Fi
const char* mqttServer    = "broker.hivemq.com";                   // Alamat broker MQTT
const int   mqttPort      = 1883;
const char* topicData     = "unsoed/project/coolerbox/data";       // Topik kirim data JSON ke dashboard
const char* topicPerintah = "unsoed/project/coolerbox/perintah";   // Topik terima perintah dari dashboard

// =========================================================================
// [2] PEMETAAN PIN HARDWARE ESP32
// =========================================================================
#define PIN_DHT        15    // Pin data sensor DHT22
#define PIN_LED_GREEN  25    // LED Hijau (Suhu Aman)
#define PIN_LED_YELLOW 26    // LED Kuning (Suhu Warning)
#define PIN_LED_RED    27    // LED Merah (Suhu Kritis / Error)
#define PIN_BUZZER     13    // Buzzer aktif (+) -> GPIO 13
#define PIN_FAN_COOL   18    // Kipas A Pendingin (ON/OFF via MOSFET #1)
#define PIN_FAN_STAB   19    // Kipas B Stabilisasi (PWM PID via MOSFET #2)

// =========================================================================
// [3] SETUP PWM 25 kHz (KOMPATIBEL ESP32 CORE V2 & V3)
// =========================================================================
#define CH_FAN_STAB 0
#define CH_BUZZER   2
#define FAN_PWM_HZ  25000    // Frekuensi PWM 25 kHz (agar kipas tidak berdengung)
#define PWM_RES     8        // Resolusi 8-bit (nilai 0 - 255)
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  void pwmBegin(int pin, int ch, int hz) { ledcAttach(pin, hz, PWM_RES); }
  void pwmDuty(int pin, int ch, int d)   { ledcWrite(pin, d); }
  void pwmTone(int pin, int ch, int hz)  { ledcWriteTone(pin, hz); }
#else
  void pwmBegin(int pin, int ch, int hz) { ledcSetup(ch, hz, PWM_RES); ledcAttachPin(pin, ch); }
  void pwmDuty(int pin, int ch, int d)   { ledcWrite(ch, d); }
  void pwmTone(int pin, int ch, int hz)  { ledcWriteTone(ch, hz); }
#endif

// =========================================================================
// [4] KONSTANTA AMBANG SUHU, PARAMETER PID, & PROTEKSI KIPAS
// =========================================================================
float setpoint = 18.5;                   // Target suhu default (18,5 °C)
const float SP_DEFAULT = 18.5;
const float SP_MIN     = 17.0;           // Batas bawah pengaturan setpoint
const float SP_MAX     = 20.0;           // Batas atas pengaturan setpoint

const float STAB_OFF_REL = 1.6;          // Kipas B mati jika suhu <= 16,9 °C (mode IDLE)
const float STAB_ON_REL  = 1.3;          // Kipas B hidup lagi jika suhu >= 17,2 °C

const float AMAN_MIN = 17.0;             // Batas bawah zona AMAN
const float AMAN_MAX = 20.0;             // Batas atas zona AMAN (pemicu Kipas A ON)
const float WARN_MAX = 23.0;             // Batas atas zona WARNING (> 23,0 °C = KRITIS)

const uint8_t DUTY_SAFE_BASE = 179;      // Duty dasar Kipas B di zona aman (~70%)
const uint8_t DUTY_WARN_BASE = 217;      // Duty awal Kipas B di zona warning (~85%)
const uint8_t DUTY_MIN       = 110;      // Batas PWM terendah (~43%) agar kipas tidak macet
const uint8_t DUTY_MAX       = 255;      // Batas PWM tertinggi (100%)
const float   FANB_FULL_C    = 23.1;     // Suhu saat Kipas B dipacu 100% penuh

const float   I_MAX          = 50.0;     // Batas maksimal koreksi Integral (±50)
const float   D_MAX          = 50.0;     // Batas maksimal koreksi Derivatif (±50)
const uint32_t KICK_MS       = 500;      // Durasi kickstart 100% saat Kipas B mulai berputar

const uint32_t FAN_MIN_ON_MS  = 10000;   // Proteksi jeda minimal Kipas A ON (10 detik)
const uint32_t FAN_MIN_OFF_MS = 10000;   // Proteksi jeda minimal Kipas A OFF (10 detik)

#define BUZZER_AKTIF 1                   // 1 = buzzer aktif, 0 = buzzer pasif
const int      BUZZER_HZ      = 4000;
const uint32_t ALARM_PULSE_MS = 75;      // Interval kedip LED merah & bunyi buzzer (75 ms)

#define DEBUG_PID 1                      // 1 = tampilkan nilai P, I, D di Serial Monitor

const uint32_t SAMPLE_MS  = 2000;        // Interval baca sensor DHT22 (tiap 2 detik)
const uint32_t PUBLISH_MS = 2000;        // Interval kirim data MQTT (tiap 2 detik)
const uint32_t PRINT_MS   = 2000;        // Interval cetak ke Serial Monitor (tiap 2 detik)

// =========================================================================
// [5] VARIABEL GLOBAL & MEMORI STATUS SISTEM
// =========================================================================
enum Status { ST_GREEN, ST_YELLOW, ST_RED };

DHTesp dht;
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);

float tempSensor = NAN, temp = NAN, hum = NAN, tempOffset = 0; // Data suhu, kelembapan & kalibrasi
bool  sensorFault = false, coolerOn = true, muted = false;     // Flag error sensor, sakelar utama & mute
uint8_t dhtFailCount = 0;                                      // Penghitung gagal baca DHT22
Status status = ST_GREEN;
String lastCmd = "NONE";
bool publishNow = false;                                       // Trigger kirim data MQTT instan

bool     fanCoolOn = false;              // Status Kipas A (true = ON)
uint8_t  fanStabDuty = 0;                // Kecepatan PWM Kipas B (0..255)
bool     stabActive = true;              // Penanda Kipas B aktif/istirahat
uint32_t tFanA = 0, kickUntil = 0;

bool  pidOn = true, pidActive = false;   // Sakelar mode PID penuh & status aktif PID
float Kp = 1.5, Ki = 0.25, Kd = 120.0;   // Konstanta tuning PID default
float pidPterm = 0, pidI = 0, pidDterm = 0, pidDf = 0, pidPrevT = NAN;

uint32_t tSample = 0, tPublish = 0, tMqttTry = 0, tWifiTry = 0, tAlarm = 0;
bool beepOn = false, alarmPulse = false;

// =========================================================================
// [6] FUNGSI EVALUASI STATUS ZONA, LED INDIKATOR, & ALARM BUZZER
// =========================================================================
const char* statusId() {                 // Label status bahasa Indonesia untuk Serial Monitor
  if (sensorFault)         return "KRITIS (sensor error)";
  if (status == ST_GREEN)  return "AMAN";
  if (status == ST_YELLOW) return "WARNING";
  return "KRITIS";
}

const char* statusText() {               // Kode status untuk dikirim ke JSON dashboard
  if (sensorFault)         return "SENSOR_ERROR";
  if (status == ST_GREEN)  return "GREEN";
  if (status == ST_YELLOW) return "YELLOW";
  return "RED";
}

const char* modeText() {                 // Mode operasional sistem saat ini
  if (!coolerOn)    return "OFF";
  if (sensorFault)  return "FAILSAFE";
  if (fanCoolOn)    return "COOLING";
  if (fanStabDuty)  return "HOLD";
  return "IDLE";
}

bool bothFansOff() { return !fanCoolOn && fanStabDuty == 0; } // Cek apakah kedua kipas mati bersamaan

const char* fansOffReason() {            // Alasan kedua kipas mati (TARGET atau MANUAL)
  if (!bothFansOff()) return "NONE";
  return coolerOn ? "TARGET" : "MANUAL";
}

void evaluateStatus() {                  // Menentukan zona warna (GREEN / YELLOW / RED)
  if (sensorFault)                               status = ST_RED;
  else if (!coolerOn)                            status = ST_RED;
  else if (temp > WARN_MAX)                      status = ST_RED;
  else if (temp >= AMAN_MIN && temp <= AMAN_MAX) status = ST_GREEN;
  else                                           status = ST_YELLOW;
}

void buzz(bool on) {                     // Mengaktifkan/mematikan pin hardware buzzer
  if (BUZZER_AKTIF) digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
  else pwmTone(PIN_BUZZER, CH_BUZZER, on ? BUZZER_HZ : 0);
}

bool alarmActive() { return status == ST_RED || bothFansOff(); } // Syarat alarm berbunyi

void updateIndicators() {                // Mengatur nyala LED & pulsa bunyi buzzer 75 ms
  static bool alarmPrev = false;
  bool aktif = alarmActive();
  if (alarmPrev && !aktif) muted = false; // Auto-reset MUTE saat kondisi kembali normal
  alarmPrev = aktif;

  if (aktif) {
    if (!alarmPulse && tAlarm == 0) { alarmPulse = true; tAlarm = millis(); }
    else if (millis() - tAlarm >= ALARM_PULSE_MS) { tAlarm = millis(); alarmPulse = !alarmPulse; }
  } else {
    alarmPulse = false;
    tAlarm = 0;
  }

  beepOn = aktif && !muted && alarmPulse;
  buzz(beepOn);

  digitalWrite(PIN_LED_GREEN,  status == ST_GREEN);
  digitalWrite(PIN_LED_YELLOW, status == ST_YELLOW);
  digitalWrite(PIN_LED_RED,    (status == ST_RED) && alarmPulse); // Kedip selaras buzzer
}

// =========================================================================
// [7] FUNGSI ALGORITMA PID & PENGGERAK PWM KIPAS B
// =========================================================================
void applyFanStab(uint8_t d) {           // Mengirim nilai PWM ke Kipas B + kickstart 500 ms
  if (d == 0) { fanStabDuty = 0; kickUntil = 0; pwmDuty(PIN_FAN_STAB, CH_FAN_STAB, 0); return; }
  if (fanStabDuty == 0) kickUntil = millis() + KICK_MS; // Dorongan 100% saat mulai dari diam
  fanStabDuty = d;
  pwmDuty(PIN_FAN_STAB, CH_FAN_STAB, (millis() < kickUntil) ? DUTY_MAX : d);
}

float computeBaseP(float t) {            // Menghitung kurva dasar komponen Proporsional (P)
  if (t >= FANB_FULL_C) {
    return DUTY_MAX;                     // Zona kritis (>= 23,1 °C) -> 100%
  }
  if (t > AMAN_MAX) {
    float warnStart = AMAN_MAX + 0.1f;   // Zona warning (20,1..23,0 °C) -> naik linear 85% ke 100%
    float span = FANB_FULL_C - warnStart;
    float ratio = constrain((t - warnStart) / span, 0.0f, 1.0f);
    return DUTY_WARN_BASE + ratio * (DUTY_MAX - DUTY_WARN_BASE);
  }
  return DUTY_SAFE_BASE + (Kp * 4.0f * (t - setpoint)); // Zona aman -> pusat 70% + koreksi Kp
}

void resetPid() {                        // Mengosongkan memori I & D saat setpoint/tuning berubah
  pidI = 0;
  pidDterm = 0;
  pidDf = 0;
  pidPrevT = NAN;
  pidActive = false;
  pidPterm = isnan(temp) ? 0.0f : computeBaseP(temp);
}

void updatePid(float dt) {               // Menghitung komponen P, I, dan D setiap 2 detik
  if (sensorFault || isnan(temp) || !coolerOn || !stabActive) {
    pidPterm = 0; pidI = 0; pidDterm = 0; pidDf = 0; pidPrevT = NAN; pidActive = false;
    return;
  }

  pidPterm = computeBaseP(temp);         // Hitung komponen P

  if (!pidOn) {                          // Jika mode PID_OFF, matikan I dan D
    pidI = 0; pidDterm = 0; pidDf = 0; pidPrevT = temp; pidActive = false;
    return;
  }

  float e = temp - setpoint;             // Hitung error suhu (aktual - target)

  if (!isnan(pidPrevT)) {
    float raw = (temp - pidPrevT) / dt;  // Laju perubahan suhu per detik
    pidDf += 0.35f * (raw - pidDf);      // Filter low-pass (alpha 0,35) peredam noise DHT22
    pidDterm = constrain(Kd * pidDf, -D_MAX, D_MAX); // Hitung komponen D (batas ±50)
  } else {
    pidDterm = 0;
  }

  float u = pidPterm + pidI + pidDterm;
  bool jenuh = (u >= DUTY_MAX && e > 0) || (u <= DUTY_MIN && e < 0); // Cek saturasi PWM
  if (!jenuh) {
    pidI = constrain(pidI + Ki * e * dt, -I_MAX, I_MAX); // Hitung komponen I (anti-windup)
  }

  pidPrevT = temp;
  pidActive = true;
}

// =========================================================================
// [8] LOGIKA HISTERESIS KIPAS A & KONTROL GABUNGAN AKTUATOR
// =========================================================================
void controlFans() {                     // Mengatur ON/OFF Kipas A dan kecepatan PWM Kipas B
  uint32_t now = millis();
  bool wantA = fanCoolOn;
  uint8_t dutyB = 0;
  bool force = false;

  if (!coolerOn) {
    wantA = false; dutyB = 0; force = true;        // Sistem dimatikan manual
  } else if (sensorFault || isnan(temp)) {
    wantA = true; dutyB = DUTY_MAX; force = true;  // Mode darurat FAILSAFE jika sensor error
  } else {
    // Histeresis Kipas A: ON > 20,0 °C, OFF <= 19,7 °C
    if (temp > AMAN_MAX)              wantA = true;
    else if (temp <= AMAN_MAX - 0.3f) wantA = false;

    // Histeresis batas bawah Kipas B: OFF <= 16,9 °C, ON >= 17,2 °C
    if (temp <= setpoint - STAB_OFF_REL)     stabActive = false;
    else if (temp >= setpoint - STAB_ON_REL) stabActive = true;

    if (stabActive) {
      if (temp >= FANB_FULL_C) {
        dutyB = DUTY_MAX;
      } else {
        float d = (pidOn && pidActive) ? (pidPterm + pidI + pidDterm) : computeBaseP(temp);
        dutyB = (uint8_t)constrain(d, (float)DUTY_MIN, (float)DUTY_MAX); // Batasi PWM 110..255
      }
    } else {
      dutyB = 0;
    }
  }

  if (wantA != fanCoolOn) {              // Terapkan proteksi jeda minimal 10 detik untuk Kipas A
    uint32_t minTime = fanCoolOn ? FAN_MIN_ON_MS : FAN_MIN_OFF_MS;
    if (force || now - tFanA >= minTime) { fanCoolOn = wantA; tFanA = now; }
  }
  digitalWrite(PIN_FAN_COOL, fanCoolOn);
  applyFanStab(dutyB);
}

// =========================================================================
// [9] AKUISISI & VALIDASI DATA SENSOR DHT22
// =========================================================================
void readSensor() {                      // Membaca suhu & kelembapan DHT22 tiap 2 detik
  TempAndHumidity d = dht.getTempAndHumidity();
  if (dht.getStatus() != DHTesp::ERROR_NONE || isnan(d.temperature)) {
    if (dhtFailCount < 3) dhtFailCount++;
    if (dhtFailCount >= 3) {             // Jika gagal baca 3x berturut-turut -> anggap sensor rusak
      sensorFault = true;
      tempSensor = NAN; temp = NAN; hum = NAN;
    }
  } else {
    dhtFailCount = 0;
    sensorFault = false;
    tempSensor = d.temperature;
    hum = d.humidity;
    temp = tempSensor + tempOffset;      // Terapkan koreksi kalibrasi offset
  }
}

// =========================================================================
// [10] KOMUNIKASI MQTT (KIRIM TELEMETRI JSON & TERIMA PERINTAH REMOTE)
// =========================================================================
void publishTelemetry() {                // Mengemas dan mengirim data JSON ke broker HiveMQ
  if (!mqtt.connected()) return;
  char tBuf[12], hBuf[12];
  if (sensorFault) { strcpy(tBuf, "null"); strcpy(hBuf, "null"); }
  else { snprintf(tBuf, sizeof(tBuf), "%.1f", temp); snprintf(hBuf, sizeof(hBuf), "%.1f", hum); }

  char json[640];
  snprintf(json, sizeof(json),
    "{\"temp\":%s,\"hum\":%s,\"cooler\":\"%s\",\"status\":\"%s\","
    "\"buzzer\":\"%s\",\"muted\":\"%s\",\"offset\":%.1f,"
    "\"setpoint\":%.1f,\"safe_min\":%.1f,\"safe_max\":%.1f,\"warn_max\":%.1f,"
    "\"fan_cool\":\"%s\",\"fan_stab\":%d,\"fan_stab_duty\":%d,"
    "\"mode\":\"%s\",\"fans_off\":\"%s\",\"fans_off_reason\":\"%s\","
    "\"pid\":\"%s\",\"pid_p\":%.1f,\"pid_i\":%.1f,\"pid_d\":%.1f,"
    "\"kp\":%.1f,\"ki\":%.2f,\"kd\":%.1f,\"last_cmd\":\"%s\",\"uptime\":%lu}",
    tBuf, hBuf,
    coolerOn ? "ON" : "OFF", statusText(),
    beepOn ? "ON" : "OFF", muted ? "YES" : "NO", tempOffset,
    setpoint, AMAN_MIN, AMAN_MAX, WARN_MAX,
    fanCoolOn ? "ON" : "OFF", (int)(fanStabDuty * 100 / 255), (int)fanStabDuty,
    modeText(), bothFansOff() ? "YES" : "NO", fansOffReason(),
    pidOn ? "ON" : "OFF", pidPterm, pidI, pidDterm,
    Kp, Ki, Kd, lastCmd.c_str(), millis() / 1000UL);

  mqtt.publish(topicData, json);         // Publish ke topik unsoed/project/coolerbox/data
}

void onMessage(char* topic, byte* payload, unsigned int len) { // Menangani perintah masuk dari dashboard
  char buf[48];
  if (len > sizeof(buf) - 1) len = sizeof(buf) - 1;
  memcpy(buf, payload, len);
  buf[len] = 0;

  String cmd(buf);
  cmd.trim();
  cmd.replace("\"", "'");
  cmd.toUpperCase();                     // Ubah ke huruf besar agar tidak case-sensitive
  String ack = "OK: " + cmd;
  bool needPidReset = false;

  if      (cmd == "COOLER_ON")  coolerOn = true;
  else if (cmd == "COOLER_OFF") coolerOn = false;
  else if (cmd == "MUTE")       muted = true;
  else if (cmd == "UNMUTE")     muted = false;
  else if (cmd == "TEMP_UP")    { setpoint = min(SP_MAX, setpoint + 0.5f); needPidReset = true; }
  else if (cmd == "TEMP_DOWN")  { setpoint = max(SP_MIN, setpoint - 0.5f); needPidReset = true; }
  else if (cmd == "TEMP_RESET") { setpoint = SP_DEFAULT; tempOffset = 0;   needPidReset = true; }
  else if (cmd == "STATUS" || cmd == "PING") { /* Langsung kirim telemetri terbaru */ }
  else if (cmd.startsWith("TEMP_SET:") || cmd.startsWith("SET:")) {
    float v = cmd.substring(cmd.indexOf(':') + 1).toFloat();
    if (v >= SP_MIN && v <= SP_MAX) { setpoint = v; needPidReset = true; }
    else ack = "ERR: setpoint harus " + String(SP_MIN, 1) + ".." + String(SP_MAX, 1);
  }
  else if (cmd.startsWith("CAL:")) {
    float v = cmd.substring(4).toFloat();
    if (v >= -5 && v <= 5) { tempOffset = v; needPidReset = true; }
    else ack = "ERR: CAL harus -5..5";
  }
  else if (cmd == "PID_ON"  || cmd == "PID ON"  || cmd == "PID:ON")  { pidOn = true;  needPidReset = true; }
  else if (cmd == "PID_OFF" || cmd == "PID OFF" || cmd == "PID:OFF") { pidOn = false; needPidReset = true; }
  else if (cmd.startsWith("KP:")) { float v = cmd.substring(3).toFloat(); if (v >= 0 && v <= 5)   { Kp = v; needPidReset = true; } else ack = "ERR: KP 0..5"; }
  else if (cmd.startsWith("KI:")) { float v = cmd.substring(3).toFloat(); if (v >= 0 && v <= 5)   { Ki = v; needPidReset = true; } else ack = "ERR: KI 0..5"; }
  else if (cmd.startsWith("KD:")) { float v = cmd.substring(3).toFloat(); if (v >= 0 && v <= 200) { Kd = v; needPidReset = true; } else ack = "ERR: KD 0..200"; }
  else ack = "ERR: perintah tidak dikenal";

  lastCmd = ack;
  Serial.println("[MQTT RX] " + ack);

  // Eksekusi perubahan perintah secara instan tanpa menunggu jadwal loop berikutnya
  if (!sensorFault && !isnan(tempSensor)) temp = tempSensor + tempOffset;
  if (needPidReset) resetPid();
  updatePid(SAMPLE_MS / 1000.0f);
  evaluateStatus();
  controlFans();
  updateIndicators();
  publishNow = true;                     // Langsung balas status terbaru ke dashboard
}

void mqttMaintain() {                    // Menjaga koneksi Wi-Fi dan broker MQTT tetap terhubung
  if (WiFi.status() != WL_CONNECTED) {
    if (millis() - tWifiTry > 10000) { tWifiTry = millis(); Serial.println("Menghubungkan WiFi ulang....."); WiFi.reconnect(); }
    return;
  }
  if (!mqtt.connected()) {
    if (millis() - tMqttTry < 5000) return;
    tMqttTry = millis();
    String cid = "esp32-coolerbox-" + String((uint32_t)ESP.getEfuseMac(), HEX); // ID unik ESP32
    Serial.print("Menghubungkan MQTT......");
    if (mqtt.connect(cid.c_str())) {
      Serial.println(" terhubung");
      mqtt.subscribe(topicPerintah);     // Subscribe topik perintah dari dashboard
      publishNow = true;
    } else {
      Serial.printf(" gagal (rc=%d), coba lagi 5 detik\n", mqtt.state());
    }
  }
  mqtt.loop();
}

// =========================================================================
// [11] PROGRAM UTAMA: INISIALISASI (SETUP) & SIKLUS BERULANG (LOOP)
// =========================================================================
void setup() {
  Serial.begin(115200);

  // Setup pin output LED & Kipas A
  pinMode(PIN_LED_GREEN, OUTPUT);
  pinMode(PIN_LED_YELLOW, OUTPUT);
  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_FAN_COOL, OUTPUT);
  digitalWrite(PIN_FAN_COOL, LOW);

  // Setup PWM Kipas B & Buzzer
  pwmBegin(PIN_FAN_STAB, CH_FAN_STAB, FAN_PWM_HZ);
  pwmDuty(PIN_FAN_STAB, CH_FAN_STAB, 0);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  if (!BUZZER_AKTIF) pwmBegin(PIN_BUZZER, CH_BUZZER, BUZZER_HZ);
  gpio_set_drive_capability((gpio_num_t)PIN_BUZZER, GPIO_DRIVE_CAP_3); // Kuatkan arus pin buzzer
  buzz(false);

  dht.setup(PIN_DHT, DHTesp::DHT22);    // Mulai sensor DHT22

  // Hubungkan ke Wi-Fi (batas waktu tunggu 10 detik; jika gagal tetap jalan mode offline)
  Serial.print("Menghubungkan WiFi");
  WiFi.begin(ssid, password);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 10000) { delay(250); Serial.print("."); }
  Serial.println(WiFi.status() == WL_CONNECTED ? " terhubung" : " gagal (mode offline, kontrol lokal tetap jalan)");

  // Konfigurasi broker MQTT (buffer 768 byte agar muat mengirim JSON 640 byte)
  mqtt.setServer(mqttServer, mqttPort);
  mqtt.setBufferSize(768);
  mqtt.setCallback(onMessage);

  // Eksekusi pembacaan & kontrol awal saat alat baru menyala
  readSensor();
  updatePid(SAMPLE_MS / 1000.0f);
  evaluateStatus();
  controlFans();
  updateIndicators();
  tMqttTry = millis() - 5000;
  mqttMaintain();
}

void loop() {
  uint32_t now = millis();

  // Tugas 1 (Tiap 2 detik): Baca sensor DHT22, hitung PID, & evaluasi zona suhu
  if (now - tSample >= SAMPLE_MS) {
    tSample = now;
    readSensor();
    updatePid(SAMPLE_MS / 1000.0f);
    evaluateStatus();
  }
   
  // Tugas 2 (Tiap 2 detik): Cetak status & nilai PID ke Serial Monitor
  static uint32_t tPrint = 0;
  static bool sudahCetak = false;
  if (!sudahCetak || now - tPrint >= PRINT_MS) {
    sudahCetak = true;
    tPrint = now;
    char sTemp[14], sB[12];
    if (sensorFault) strcpy(sTemp, "ERROR"); else snprintf(sTemp, sizeof(sTemp), "%.1f C", temp);
    if (fanStabDuty == 0) strcpy(sB, "OFF"); else snprintf(sB, sizeof(sB), "ON %d%%", (int)(fanStabDuty * 100 / 255));

    Serial.printf("Suhu: %s | Status: %s | Kipas A: %s | Kipas B: %s | Kedua kipas mati: %s\n",
                  sTemp, statusId(), fanCoolOn ? "ON" : "OFF", sB, bothFansOff() ? "YA" : "TIDAK");
#if DEBUG_PID
    Serial.printf("PID: %s | P=%.1f | I=%.1f | D=%.1f | Kp=%.1f Ki=%.2f Kd=%.1f\n",
                  pidOn ? "ON" : "OFF", pidPterm, pidI, pidDterm, Kp, Ki, Kd);
#endif
  }

  // Tugas Real-Time (Setiap siklus loop): Update kipas, LED/buzzer, & koneksi MQTT
  controlFans();
  updateIndicators();
  mqttMaintain();

  // Tugas 3 (Tiap 2 detik atau instan saat ada perintah masuk): Kirim JSON ke dashboard
  if (publishNow || now - tPublish >= PUBLISH_MS) {
    publishNow = false;
    tPublish = now;
    publishTelemetry();
  }
}