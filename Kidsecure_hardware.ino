#include <SPI.h>
#include <MFRC522.h>
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ESP32Servo.h>
#include <ArduinoJson.h>

#define RST_PIN 22
#define SS_PIN 21
#define BUZZER 15
#define SERVO_PIN 4
#define GREEN_LED 25
#define RED_LED 26

MFRC522 mfrc522(SS_PIN, RST_PIN);
Servo gateServo;

const int SERVO_CLOSED = 0;
const int SERVO_OPEN = 90;
const unsigned long GATE_OPEN_MS = 3000; // how long gate stays open

#define WIFI_SSID "GlobeAtHome_6F2AE_2.4"
#define WIFI_PASSWORD "yqYyH6Wd"

const char* API_URL = "https://kidsecure-backend.onrender.com/api/device/scan";
const char* DEVICE_SECRET = "dd1985e4df211852310d6b042530ef2e7e0c930399edd456723fd00438dd96c0";

// Prevents the same card from being scanned repeatedly if left near the
// reader — without this, one tap could log dozens of IN/OUT flips per second.
unsigned long lastScanTime = 0;
const unsigned long SCAN_COOLDOWN_MS = 3000;

void setup() {
  Serial.begin(9600);
  delay(1000);
  Serial.println();

  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true);
  delay(1000);

  Serial.print("Connecting to AP: ");
  Serial.println(WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    Serial.print(".");
    delay(500);
    attempts++;
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println();
    Serial.println("FAILED TO CONNECT. Status code: " + String(WiFi.status()));
    Serial.println("Will retry in main loop.");
  }
  Serial.println("");
  Serial.println("WiFi connected.");
  Serial.println("IP address: ");
  Serial.println(WiFi.localIP());
  Serial.println();

  pinMode(BUZZER, OUTPUT);
  pinMode(GREEN_LED, OUTPUT);
  pinMode(RED_LED, OUTPUT);
  digitalWrite(GREEN_LED, LOW);
  digitalWrite(RED_LED, LOW);

  gateServo.setPeriodHertz(50);
  gateServo.attach(SERVO_PIN, 500, 2400);
  gateServo.write(SERVO_CLOSED);

  SPI.begin();
  mfrc522.PCD_Init();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    delay(2000);
    return;
  }

  if (!mfrc522.PICC_IsNewCardPresent()) { return; }
  if (!mfrc522.PICC_ReadCardSerial()) { return; }

  unsigned long now = millis();
  if (now - lastScanTime < SCAN_COOLDOWN_MS) {
    mfrc522.PICC_HaltA();
    return;
  }
  lastScanTime = now;

  String uid = getUIDString();
  Serial.println();
  Serial.print(F("Card scanned, UID: "));
  Serial.println(uid);

  sendScanToBackend(uid);

  mfrc522.PICC_HaltA();
  mfrc522.PCD_StopCrypto1();
}

String getUIDString() {
  String uidStr = "";
  for (byte i = 0; i < mfrc522.uid.size; i++) {
    if (mfrc522.uid.uidByte[i] < 0x10) uidStr += "0";
    uidStr += String(mfrc522.uid.uidByte[i], HEX);
  }
  uidStr.toUpperCase();
  return uidStr;
}

void sendScanToBackend(String uid) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi not connected, cannot verify scan.");
    handleDenied();
    return;
  }

  WiFiClientSecure client;
  client.setInsecure(); // Render's cert is valid, but ESP32 doesn't carry
                          // a full CA bundle by default; this skips
                          // certificate validation. Fine for this project's
                          // scope, but worth knowing it's a simplification.

    HTTPClient https;
  https.begin(client, API_URL);
  https.addHeader("Content-Type", "application/json");
  https.addHeader("X-Device-Secret", DEVICE_SECRET);
  https.setTimeout(45000); // Render free tier can cold-start up to ~45s

  String body = "{\"rfidTag\":\"" + uid + "\"}";
  Serial.println("Sending: " + body);

  int httpCode = https.POST(body);

  if (httpCode == 200) {
    String response = https.getString();
    Serial.println("Response: " + response);
    handleResponse(response);
  } else {
    Serial.printf("Request failed, HTTP code: %d\n", httpCode);
    handleDenied();
  }

  https.end();
}

void handleResponse(String jsonResponse) {
  StaticJsonDocument<256> doc;
  DeserializationError error = deserializeJson(doc, jsonResponse);

  if (error) {
    Serial.print("JSON parse failed: ");
    Serial.println(error.c_str());
    handleDenied();
    return;
  }

  const char* result = doc["result"];

  if (result && strcmp(result, "granted") == 0) {
    const char* type = doc["type"];
    const char* studentName = doc["studentName"];
    Serial.print("Granted: ");
    Serial.print(studentName ? studentName : "unknown");
    Serial.print(" - ");
    Serial.println(type ? type : "unknown");
    handleGranted();
  } else {
    const char* reason = doc["reason"];
    Serial.print("Denied: ");
    Serial.println(reason ? reason : "unknown reason");
    handleDenied();
  }
}

void handleGranted() {
  digitalWrite(GREEN_LED, HIGH);
  digitalWrite(RED_LED, LOW);

  buzzSuccess();
  gateServo.write(SERVO_OPEN);
  delay(GATE_OPEN_MS);
  gateServo.write(SERVO_CLOSED);
  digitalWrite(GREEN_LED, LOW);
}

void handleDenied() {
  digitalWrite(RED_LED, HIGH);
  digitalWrite(GREEN_LED, LOW);

  buzzInvalid();

  delay(1000);
  digitalWrite(RED_LED, LOW);
  // Servo stays at SERVO_CLOSED — no movement on invalid/denied scan
}

void buzzSuccess() {
  tone(BUZZER, 1500, 150);
  delay(200);
  tone(BUZZER, 1500, 150);
  delay(200);
}

void buzzInvalid() {
  tone(BUZZER, 400, 500);
  delay(500);
}