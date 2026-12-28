#include <WiFi.h>
#include <PubSubClient.h>
#include <ESP32Servo.h>

// Konfigurasi Jaringan Wi-Fi Virtual Wokwi
const char* ssid = "Wokwi-GUEST";
const char* password = "";

// Konfigurasi MQTT Broker Publik
const char* mqtt_server = "broker.hivemq.com";
const int mqtt_port = 1883;

// Samakan dengan kolom Device ID di Web Dashboard
const String DEVICE_ID = "arm_iot_01";

WiFiClient espClient;
PubSubClient client(espClient);

// Objek Servo untuk 4 Sendi
Servo servoBase;
Servo servoShoulder;
Servo servoElbow;
Servo servoGripper;

// Pemetaan Pin GPIO ESP32
const int pinBase = 13;        // Joint 1 (Base / theta 1)
const int pinShoulder = 14;    // Joint 2 (Shoulder / theta 2)
const int pinElbow = 27;       // Joint 3 (Elbow / theta 3)
const int pinGripper = 26;     // End-Effector (Gripper)
const int pinBtnHome = 32;     // Push Button Home Position
const int pinLimitSwitch = 33; // Slide Switch / Limit Switch Pengaman
const int pinLedStatus = 2;    // LED Indikator MQTT

// Variabel sudut saat ini & target (untuk smooth movement)
int curBase = 90, curShoulder = 90, curElbow = 90, curGripper = 45;
int tgtBase = 90, tgtShoulder = 90, tgtElbow = 90, tgtGripper = 45;

// Status pengaman & debounce
bool limitActive = false;
bool lastLimitState = false;
bool lastBtnState = HIGH;
unsigned long lastStepTime = 0;
const unsigned long stepInterval = 15; // ms per 1 derajat (smooth movement)

// Topik MQTT
String topicCmdBase, topicStateBase;

void publishTelemetry(String joint, int angle) {
  if (client.connected()) {
    String topic = topicStateBase + "/" + joint;
    client.publish(topic.c_str(), String(angle).c_str());
  }
}

void publishLimitStatus(bool isLimit) {
  if (client.connected()) {
    String topic = "praktikum/" + DEVICE_ID + "/status/limit";
    client.publish(topic.c_str(), isLimit ? "LIMIT_REACHED" : "AMAN");
  }
}

void setHomePosition() {
  if (limitActive) {
    Serial.println("[PERINGATAN] Tidak dapat bergerak ke Home, Limit Switch Aktif!");
    return;
  }
  tgtBase = 90;
  tgtShoulder = 90;
  tgtElbow = 90;
  tgtGripper = 45;
  Serial.println("[AKSI] Menuju Home Position (90, 90, 90, 45)");
}

void setup_wifi() {
  delay(10);
  Serial.println();
  Serial.print("Menghubungkan ke Wi-Fi: ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWi-Fi Terhubung!");
  Serial.print("Alamat IP: ");
  Serial.println(WiFi.localIP());
}

void callback(char* topic, byte* payload, unsigned int length) {
  String topikStr = String(topic);
  String pesanStr = "";
  for (unsigned int i = 0; i < length; i++) {
    pesanStr += (char)payload[i];
  }

  // Jika limit switch aktif, abaikan perintah gerak
  if (limitActive) {
    Serial.println("[TERBLOKIR] Limit Switch Aktif! Perintah diabaikan.");
    publishLimitStatus(true);
    return;
  }

  int sudut = constrain(pesanStr.toInt(), 0, 180);
  Serial.print("Topik: ");
  Serial.print(topikStr);
  Serial.print(" | Target Sudut: ");
  Serial.println(sudut);

  if (topikStr.endsWith("/base")) {
    tgtBase = sudut;
  } else if (topikStr.endsWith("/shoulder")) {
    tgtShoulder = sudut;
  } else if (topikStr.endsWith("/elbow")) {
    tgtElbow = sudut;
  } else if (topikStr.endsWith("/gripper")) {
    tgtGripper = sudut;
  }
}

void reconnect() {
  while (!client.connected()) {
    digitalWrite(pinLedStatus, LOW);
    Serial.print("Menghubungkan ke MQTT Broker...");
    String clientId = "ESP32Arm-" + String(random(0xffff), HEX);
    if (client.connect(clientId.c_str())) {
      Serial.println("Terhubung!");
      digitalWrite(pinLedStatus, HIGH);

      String subTopic = topicCmdBase + "/#";
      client.subscribe(subTopic.c_str());
      Serial.println("Subscribe ke: " + subTopic);

      // Baca status limit switch saat pertama terhubung
      limitActive = (digitalRead(pinLimitSwitch) == HIGH);
      lastLimitState = limitActive;

      // Kirim status awal ke Web Dashboard
      publishTelemetry("base", curBase);
      publishTelemetry("shoulder", curShoulder);
      publishTelemetry("elbow", curElbow);
      publishTelemetry("gripper", curGripper);
      publishLimitStatus(limitActive);
    } else {
      Serial.print("Gagal, rc=");
      Serial.print(client.state());
      Serial.println(" mencoba lagi dalam 2 detik...");
      delay(2000);
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(pinLedStatus, OUTPUT);
  pinMode(pinBtnHome, INPUT_PULLUP);
  pinMode(pinLimitSwitch, INPUT_PULLUP);

  topicCmdBase = "praktikum/" + DEVICE_ID + "/cmd";
  topicStateBase = "praktikum/" + DEVICE_ID + "/state";

  // Inisialisasi Servo PWM
  servoBase.attach(pinBase, 500, 2400);
  servoShoulder.attach(pinShoulder, 500, 2400);
  servoElbow.attach(pinElbow, 500, 2400);
  servoGripper.attach(pinGripper, 500, 2400);

  // Posisi Awal (Home Position)
  servoBase.write(curBase);
  servoShoulder.write(curShoulder);
  servoElbow.write(curElbow);
  servoGripper.write(curGripper);

  setup_wifi();
  client.setServer(mqtt_server, mqtt_port);
  client.setCallback(callback);
}

void loop() {
  if (!client.connected()) {
    reconnect();
  }
  client.loop();

  // 1. Pembacaan Limit Switch Pengaman
  // Posisi awal di kiri (LOW) = AMAN, digeser ke kanan (HIGH) = LIMIT REACHED
  limitActive = (digitalRead(pinLimitSwitch) == HIGH);
  if (limitActive != lastLimitState) {
    lastLimitState = limitActive;
    if (limitActive) {
      Serial.println("!!! BAHAYA: LIMIT SWITCH TERPICU - GERAKAN DIHENTIKAN !!!");
      tgtBase = curBase;
      tgtShoulder = curShoulder;
      tgtElbow = curElbow;
      tgtGripper = curGripper;
    } else {
      Serial.println("[INFO] Limit Switch Normal - Sistem Siap Digunakan.");
    }
    publishLimitStatus(limitActive);
  }

  // 2. Pembacaan Push Button Lokal (Home Position)
  bool btnState = digitalRead(pinBtnHome);
  if (btnState == LOW && lastBtnState == HIGH) {
    delay(50);
    if (digitalRead(pinBtnHome) == LOW) {
      setHomePosition();
    }
  }
  lastBtnState = btnState;

  // 3. Eksekusi Pergerakan Halus (Smooth Movement) jika Limit Switch Aman
  if (!limitActive && (millis() - lastStepTime >= stepInterval)) {
    lastStepTime = millis();

    if (curBase != tgtBase) {
      curBase += (tgtBase > curBase) ? 1 : -1;
      servoBase.write(curBase);
      if (curBase == tgtBase) publishTelemetry("base", curBase);
    }
    if (curShoulder != tgtShoulder) {
      curShoulder += (tgtShoulder > curShoulder) ? 1 : -1;
      servoShoulder.write(curShoulder);
      if (curShoulder == tgtShoulder) publishTelemetry("shoulder", curShoulder);
    }
    if (curElbow != tgtElbow) {
      curElbow += (tgtElbow > curElbow) ? 1 : -1;
      servoElbow.write(curElbow);
      if (curElbow == tgtElbow) publishTelemetry("elbow", curElbow);
    }
    if (curGripper != tgtGripper) {
      curGripper += (tgtGripper > curGripper) ? 1 : -1;
      servoGripper.write(curGripper);
      if (curGripper == tgtGripper) publishTelemetry("gripper", curGripper);
    }
  }
}
