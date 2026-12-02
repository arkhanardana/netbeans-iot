#include <ESP8266WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>

#include <OneWire.h>
#include <DallasTemperature.h>
#include <Servo.h>
#include <DHT.h> // Library untuk DHT11

// =====================================================
// WIFI
// =====================================================

const char* WIFI_SSID = "fatur";
const char* WIFI_PASSWORD = "123454321";

// =====================================================
// HIVEMQ CLOUD
// =====================================================

const char* MQTT_SERVER =
  "be975683929a42428ec88681c0295a02.s1.eu.hivemq.cloud";

const int MQTT_PORT = 8883;

const char* MQTT_USERNAME =
  "netbeans-iot";

const char* MQTT_PASSWORD =
  "Netbeans_123";

// =====================================================
// MQTT TOPIC
// =====================================================

const char* MQTT_TOPIC =
  "iot/esp8266/data";

const char* MQTT_CMD_TOPIC =
  "iot/esp8266/cmd";

// =====================================================
// PIN
// =====================================================

// DHT11
#define DHT_PIN D4

// DS18B20
#define ONE_WIRE_BUS D2

// Sensor Gas
#define GAS_PIN A0

// Buzzer
#define BUZZER_PIN D5

// Raindrop
#define RAINDROP_PIN D6

// Servo
#define SERVO_PIN D7

// =====================================================
// TELEGRAM ALERT
// =====================================================

const char* TELEGRAM_BOT_TOKEN =
  "9087700556:AAHwepNw64bTWPv2XsA9VCv_DLO9lC59m-U";

const char* TELEGRAM_CHAT_ID =
  "5739419770";

// Jeda minimal antar alert untuk kondisi yang sama (ms)
#define ALERT_COOLDOWN_MS 60000UL

// =====================================================
// BATAS GAS
// =====================================================

#define GAS_THRESHOLD 400

// =====================================================
// POSISI SERVO
// =====================================================

#define SERVO_OPEN 180
#define SERVO_CLOSE 0

// =====================================================
// SENSOR SETUP
// =====================================================

// DHT11
#define DHT_TYPE DHT11
DHT dht(DHT_PIN, DHT_TYPE);

// DS18B20
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);

// =====================================================
// SERVO
// =====================================================

Servo jemuranServo;

// Status jemuran
bool jemuranTertutup = false;
bool manualOverride = false;
bool forcePublish = false;

// Interval baca sensor & publish MQTT (ms)
#define PUBLISH_INTERVAL_MS 2000UL
unsigned long lastPublishTime = 0;

// Status alert Telegram (anti-spam)
bool rainAlertSent = false;
unsigned long lastRainAlertTime = 0;
bool gasAlertSent = false;
unsigned long lastGasAlertTime = 0;

// =====================================================
// MQTT
// =====================================================

WiFiClientSecure espClient;
PubSubClient mqttClient(espClient);

// =====================================================
// WIFI
// =====================================================

void setupWiFi() {

  Serial.println();
  Serial.println("Menghubungkan WiFi...");

  WiFi.begin(
    WIFI_SSID,
    WIFI_PASSWORD
  );

  while (WiFi.status() != WL_CONNECTED) {

    delay(500);

    Serial.print(".");
  }

  Serial.println();
  Serial.println("WiFi terhubung!");

  Serial.print("IP ESP8266 : ");
  Serial.println(WiFi.localIP());
}

// =====================================================
// MQTT
// =====================================================

void connectMQTT() {

  while (!mqttClient.connected()) {

    Serial.println();
    Serial.print("Menghubungkan MQTT...");

    String clientId =
      "ESP8266-" +
      String(ESP.getChipId());

    if (
      mqttClient.connect(
        clientId.c_str(),
        MQTT_USERNAME,
        MQTT_PASSWORD
      )
    ) {

      Serial.println(" BERHASIL!");

      Serial.print("MQTT Broker : ");
      Serial.println(MQTT_SERVER);

      if (mqttClient.subscribe(MQTT_CMD_TOPIC)) {
        Serial.print("Subscribe   : ");
        Serial.println(MQTT_CMD_TOPIC);
      } else {
        Serial.print("Subscribe GAGAL: ");
        Serial.println(MQTT_CMD_TOPIC);
      }

    } else {

      Serial.print(" GAGAL, rc=");
      Serial.println(mqttClient.state());

      Serial.println("Coba lagi 5 detik...");

      delay(5000);
    }
  } 
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg = "";
  msg.reserve(length + 1);
  for (unsigned int i = 0; i < length; i++) {
    msg += (char)payload[i];
  }

  Serial.print("MQTT Masuk [");
  Serial.print(topic);
  Serial.print("]: ");
  Serial.println(msg);

  if (String(topic) != MQTT_CMD_TOPIC) {
    return;
  }

  int valueIdx = msg.indexOf("\"value\"");
  if (msg.indexOf("\"servo\"") == -1 || valueIdx == -1) {
    return;
  }

  int colonIdx = msg.indexOf(':', valueIdx);
  if (colonIdx == -1) {
    return;
  }

  String valStr = msg.substring(colonIdx + 1);
  valStr.trim();

  if (valStr.length() == 0 || (!isDigit(valStr[0]) && valStr[0] != '-')) {
    return;
  }

  int targetServo = valStr.toInt();

  if (targetServo == SERVO_OPEN) {
    if (digitalRead(RAINDROP_PIN) == LOW) {
      Serial.println("Perintah buka ditolak: sedang hujan.");
      return;
    }
    jemuranServo.write(SERVO_OPEN);
    jemuranTertutup = false;
    manualOverride = false;
    forcePublish = true;
    Serial.println("Perintah MQTT: Jemuran DIBUKA (180 deg)");
  } else if (targetServo == SERVO_CLOSE) {
    jemuranServo.write(SERVO_CLOSE);
    jemuranTertutup = true;
    manualOverride = true;
    forcePublish = true;
    Serial.println("Perintah MQTT: Jemuran DITUTUP (0 deg)");
  } else {
    Serial.println("Perintah MQTT diabaikan: nilai servo harus 0 atau 180.");
  }
}

// =====================================================
// TELEGRAM
// =====================================================

bool kirimTelegram(String pesan) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Telegram gagal: WiFi tidak terhubung.");
    return false;
  }

  WiFiClientSecure tgClient;
  tgClient.setInsecure();
  tgClient.setBufferSizes(4096, 1024);
  tgClient.setTimeout(5000);

  if (!tgClient.connect("api.telegram.org", 443)) {
    Serial.println("Telegram gagal: tidak bisa konek ke api.telegram.org");
    return false;
  }

  // Escape karakter khusus JSON pada pesan
  pesan.replace("\\", "\\\\");
  pesan.replace("\"", "\\\"");
  pesan.replace("\n", "\\n");

  String body =
    "{\"chat_id\":\"" + String(TELEGRAM_CHAT_ID) +
    "\",\"text\":\"" + pesan + "\"}";

  tgClient.print(
    "POST /bot" + String(TELEGRAM_BOT_TOKEN) + "/sendMessage HTTP/1.1\r\n" +
    "Host: api.telegram.org\r\n" +
    "Content-Type: application/json\r\n" +
    "Connection: close\r\n" +
    "Content-Length: " + String(body.length()) + "\r\n\r\n" +
    body
  );

  unsigned long start = millis();
  while (tgClient.connected() && !tgClient.available()) {
    if (millis() - start > 5000) {
      Serial.println("Telegram timeout menunggu respons.");
      tgClient.stop();
      return false;
    }
    delay(10);
  }

  String statusLine = tgClient.readStringUntil('\n');
  statusLine.trim();
  Serial.print("Telegram HTTP: ");
  Serial.println(statusLine);

  tgClient.stop();
  return statusLine.indexOf("200") != -1;
}

void prosesAlertTelegram(
  bool kondisiAktif,
  bool &sudahTerkirim,
  unsigned long &waktuTerakhirKirim,
  const String &pesan
) {
  unsigned long sekarang = millis();
  if (kondisiAktif) {
    if (
      !sudahTerkirim &&
      (waktuTerakhirKirim == 0 || sekarang - waktuTerakhirKirim >= ALERT_COOLDOWN_MS)
    ) {
      if (kirimTelegram(pesan)) {
        sudahTerkirim = true;
        waktuTerakhirKirim = sekarang;
      }
    }
  } else {
    sudahTerkirim = false;
  }
}

// =====================================================
// SETUP
// =====================================================

void setup() {

  Serial.begin(115200);

  Serial.println();
  Serial.println("==============================");
  Serial.println(" SISTEM JEMURAN OTOMATIS");
  Serial.println("==============================");

  // ===================================================
  // DHT11
  // ===================================================
  
  dht.begin();
  Serial.println("DHT11 siap.");

  // ===================================================
  // DS18B20
  // ===================================================
  
  pinMode(ONE_WIRE_BUS, INPUT_PULLUP);
  sensors.begin();

  Serial.println("DS18B20 siap.");

  // ===================================================
  // SENSOR GAS
  // ===================================================

  pinMode(
    GAS_PIN,
    INPUT
  );

  Serial.println("Sensor gas siap.");

  // ===================================================
  // BUZZER
  // ===================================================

  pinMode(
    BUZZER_PIN,
    OUTPUT
  );

  digitalWrite(
    BUZZER_PIN,
    LOW
  );

  Serial.println("Buzzer siap.");

  // ===================================================
  // RAINDROP
  // ===================================================

  pinMode(
    RAINDROP_PIN,
    INPUT
  );

  Serial.println("Raindrop siap.");

  // ===================================================
  // SERVO
  // ===================================================

  jemuranServo.attach(
    SERVO_PIN
  );

  // Posisi awal jemuran terbuka
  jemuranServo.write(
    SERVO_OPEN
  );

  jemuranTertutup = false;

  Serial.println("Servo siap.");
  Serial.println("Jemuran: TERBUKA");

  // ===================================================
  // WIFI
  // ===================================================

  setupWiFi();  

  // ===================================================
  // TLS
  // ===================================================

  // Untuk testing.
  // Sertifikat HiveMQ tidak divalidasi.
  espClient.setInsecure();

  // ===================================================
  // MQTT
  // ===================================================

  mqttClient.setServer(
    MQTT_SERVER,
    MQTT_PORT
  );
  mqttClient.setCallback(mqttCallback);

  Serial.println();
  Serial.println("Semua sensor siap.");

  delay(2000);
}

// =====================================================
// LOOP
// =====================================================

void loop() {

  // ===================================================
  // PASTIKAN MQTT TERSAMBUNG
  // ===================================================

  if (!mqttClient.connected()) {

    connectMQTT();
  }

  mqttClient.loop();

  unsigned long now = millis();
  if (!forcePublish && lastPublishTime != 0 && (now - lastPublishTime < PUBLISH_INTERVAL_MS)) {
    delay(10);
    return;
  }
  forcePublish = false;
  lastPublishTime = now;

  // ===================================================
  // BACA DHT11
  // ===================================================
  
  float kelembaban = dht.readHumidity();
  float suhuDHT = dht.readTemperature();

  // ===================================================
  // BACA SUHU DS18B20
  // ===================================================

  sensors.requestTemperatures();

  float suhuDS =
    sensors.getTempCByIndex(0);

  // ===================================================
  // BACA SENSOR GAS
  // ===================================================

  int gasValue =
    analogRead(GAS_PIN);

  // ===================================================
  // BACA RAINDROP
  // ===================================================

  int rainStatus =
    digitalRead(RAINDROP_PIN);

  // ===================================================
  // STATUS HUJAN
  // ===================================================

  bool hujan;

  // Kebanyakan modul raindrop:
  // LOW  = air/hujan terdeteksi
  // HIGH = tidak ada air

  if (rainStatus == LOW) {

    hujan = true;

  } else {

    hujan = false;
  }

  // ===================================================
  // KONTROL SERVO JEMURAN
  // ===================================================

  if (hujan) {

    // Hujan terdeteksi: selalu tutup jemuran dan reset mode manual
    manualOverride = false;
    if (!jemuranTertutup) {

      Serial.println("HUJAN TERDETEKSI!");
      Serial.println("Jemuran ditutup...");

      jemuranServo.write(SERVO_CLOSE);

      jemuranTertutup = true;
    }

  } else {

    // Tidak hujan: buka otomatis hanya jika tidak sedang ditutup manual
    if (jemuranTertutup && !manualOverride) {

      Serial.println();
      Serial.println("Hujan berhenti.");
      Serial.println("Jemuran membuka...");

      jemuranServo.write(
        SERVO_OPEN
      );

      jemuranTertutup = false;
    }
  }

  // ===================================================
  // BUZZER
  // ===================================================

  bool buzzerStatus =
    gasValue >= GAS_THRESHOLD;

  if (buzzerStatus) {

    digitalWrite(
      BUZZER_PIN,
      HIGH
    );

  } else {

    digitalWrite(
      BUZZER_PIN,
      LOW
    );
  }

  // ===================================================
  // KIRIM ALERT TELEGRAM (HUJAN & GAS)
  // ===================================================

  prosesAlertTelegram(
    hujan,
    rainAlertSent,
    lastRainAlertTime,
    "PERINGATAN HUJAN - Griya Waskita\n"
    "Hujan terdeteksi oleh sensor!\n"
    "Jemuran otomatis ditutup (Servo: " +
      String(jemuranTertutup ? SERVO_CLOSE : SERVO_OPEN) + " deg)."
  );

  prosesAlertTelegram(
    buzzerStatus,
    gasAlertSent,
    lastGasAlertTime,
    "BAHAYA KEBOCORAN GAS - Griya Waskita\n"
    "Nilai gas: " + String(gasValue) + " (Batas: " + String(GAS_THRESHOLD) + ")\n"
    "Buzzer: ON"
  );

  // ===================================================
  // SERIAL MONITOR
  // ===================================================

  Serial.println();
  Serial.println("==============================");

  // DHT11
  Serial.print("Suhu DHT : ");
  if (isnan(suhuDHT)) {
    Serial.println("--");
  } else {
    Serial.print(suhuDHT);
    Serial.println(" °C");
  }

  Serial.print("Kelembaban : ");
  if (isnan(kelembaban)) {
    Serial.println("--");
  } else {
    Serial.print(kelembaban);
    Serial.println(" %");
  }

  // SUHU DS18B20

  Serial.print("Suhu Air : ");

  if (
    suhuDS == DEVICE_DISCONNECTED_C
  ) {

    Serial.println("--");

  } else {

    Serial.print(suhuDS);
    Serial.println(" °C");
  }

  // GAS

  Serial.print("Gas      : ");
  Serial.println(gasValue);

  // BUZZER

  Serial.print("Buzzer   : ");

  if (buzzerStatus) {

    Serial.println("ON");

  } else {

    Serial.println("OFF");
  }

  // HUJAN

  Serial.print("Hujan    : ");

  if (hujan) {

    Serial.println("TERDETEKSI");

  } else {

    Serial.println("TIDAK");
  }

  // SERVO

  Serial.print("Servo    : ");

  if (jemuranTertutup) {

    Serial.println("0° - TERTUTUP");

  } else {

    Serial.println("180° - TERBUKA");
  }

  Serial.println("==============================");

  // ===================================================
  // BUAT JSON
  // ===================================================

  String payload = "{";

  // SUHU DHT11
  payload += "\"suhu_udara\":";
  if (isnan(suhuDHT)) {
    payload += "null";
  } else {
    payload += String(suhuDHT, 2);
  }

  // KELEMBABAN DHT11
  payload += ",\"kelembaban\":";
  if (isnan(kelembaban)) {
    payload += "null";
  } else {
    payload += String(kelembaban, 2);
  }

  // SUHU DS18B20
  payload += ",\"suhu_air\":";
  if (
    suhuDS == DEVICE_DISCONNECTED_C
  ) {

    payload += "null";

  } else {

    payload += String(
      suhuDS,
      2
    );
  }

  // GAS
  payload += ",\"gas\":";
  payload += String(
    gasValue
  );

  // BUZZER
  payload += ",\"buzzer\":";
  payload += (
    buzzerStatus
    ? "true"
    : "false"
  );

  // HUJAN
  payload += ",\"hujan\":";
  payload += (
    hujan
    ? "true"
    : "false"
  );

  // SERVO
  payload += ",\"servo\":";
  payload += String(
    jemuranTertutup
    ? SERVO_CLOSE
    : SERVO_OPEN
  );

  payload += "}";

  // ===================================================
  // PUBLISH MQTT
  // ===================================================

  Serial.print("Publish: ");
  Serial.println(payload);

  bool success =
    mqttClient.publish(
      MQTT_TOPIC,
      payload.c_str()
    );

  if (success) {

    Serial.println(
      "MQTT Publish: BERHASIL"
    );

  } else {

    Serial.println(
      "MQTT Publish: GAGAL"
    );
  }

  Serial.println(
    "------------------------------"
  );
}