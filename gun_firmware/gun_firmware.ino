#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>

// Joins the car's open AP (ESP32-CAM Robot, 192.168.4.1) as a station with
// a fixed IP, so the laptop reaches both boards on one WiFi network.
const char* ssid = "ESP32-CAM Robot";
const char* password = "";
IPAddress localIP(192, 168, 4, 2);
IPAddress gateway(192, 168, 4, 1);
IPAddress subnet(255, 255, 255, 0);

// Tilt limits: narrow these to the mount's physical range.
// Measured on the mount: the gun's usable range, and the angle where it
// sits level (also the power-on angle). Keep in step with the TILT_*
// values in ui_laptop_control.html.
#define TILT_MIN 80
#define TILT_MAX 150
#define TILT_DEFAULT 115   // level

// Shots closer together than this are ignored, so a duplicate request
// can't double-fire.
#define FIRE_COOLDOWN_MS 300
// Motor-on time per shot. 150 ms let the gearbox cycle 2-3 times (one
// shot is ~50-75 ms). Tune: if a press gives no shot, raise by 10; if it
// still double-fires, lower by 5-10. Re-check on a full battery.
#define FIRE_PULSE_MS 60

// Pin သတ်မှတ်ချက်များ
#define SERVO_PIN 21   // Tilt Servo Pin
#define FIRE_PIN 18    // D4184 MOSFET Trigger Pin

// HC-SR04 ultrasonic sensor, facing forward next to the car's camera.
// Powered from 3V3, so Echo is 3.3V and wires straight to the pin. If it
// is moved to 5V, Echo needs a 1k/2k divider: 5V on a GPIO damages it.
#define TRIG_PIN 26
#define ECHO_PIN 27
// One reading per period; /distance only returns the latest one, so page
// polls never trigger extra pings.
#define DIST_PERIOD_MS 100
// Longest echo to wait for (~4 m). No echo by then = nothing in range.
// Also the most a reading can block loop(), so keep it short.
#define ECHO_TIMEOUT_US 25000

Servo tiltServo;
WebServer server(80);

// သန့်ရှင်းသော Web UI (Emoji နှင့် စာလုံးပျက် သင်္ကေတများ မပါဝင်ပါ)
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>UGV Gun Control</title>
  <style>
    body {
      font-family: Arial, sans-serif;
      background-color: #1e242b;
      color: #ffffff;
      text-align: center;
      margin: 0;
      padding: 20px;
    }
    .container {
      max-width: 400px;
      margin: auto;
      background: #2b333c;
      padding: 25px;
      border-radius: 12px;
      box-shadow: 0 4px 10px rgba(0,0,0,0.5);
    }
    h2 {
      color: #38ef7d;
      margin-bottom: 25px;
    }
    .card {
      background: #37414b;
      padding: 15px;
      border-radius: 8px;
      margin-bottom: 25px;
    }
    p {
      font-size: 16px;
      margin-bottom: 10px;
    }
    .slider {
      -webkit-appearance: none;
      width: 100%;
      height: 12px;
      border-radius: 6px;
      background: #11998e;
      outline: none;
    }
    .slider::-webkit-slider-thumb {
      -webkit-appearance: none;
      appearance: none;
      width: 26px;
      height: 26px;
      border-radius: 50%;
      background: #38ef7d;
      cursor: pointer;
    }
    .btn-fire {
      background: linear-gradient(135deg, #ff416c, #ff4b2b);
      border: none;
      color: white;
      padding: 16px 0;
      width: 100%;
      font-size: 20px;
      font-weight: bold;
      border-radius: 30px;
      cursor: pointer;
      box-shadow: 0 0 15px rgba(255, 75, 43, 0.4);
      transition: 0.2s;
    }
    .btn-fire:active {
      transform: scale(0.96);
    }
  </style>
</head>
<body>
  <div class="container">
    <h2>QD-005 GUN CONTROL</h2>
    
    <div class="card">
      <p>Elevation / Pitch (Tilt)</p>
      <p><span id="servoPos">115</span>&deg;</p>
      <input type="range" min="80" max="150" value="115" class="slider" id="servoSlider" oninput="sendServo(this.value)">
    </div>

    <button class="btn-fire" onclick="fireGun()">FIRE</button>
  </div>

  <script>
    function sendServo(pos) {
      document.getElementById("servoPos").innerText = pos;
      fetch("/servo?pos=" + pos);
    }
    function fireGun() {
      fetch("/fire");
    }
  </script>
</body>
</html>
)rawliteral";

unsigned long lastFireMs = 0;
bool hasFired = false;

// Lets the laptop page read replies (it is served from another origin).
float lastDistanceCm = -1;   // -1: nothing in range / no reading yet
unsigned long lastDistanceMs = 0;

void measureDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  unsigned long us = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);
  // Sound covers 1 cm and back in ~58 us.
  lastDistanceCm = us ? us / 58.0 : -1;
}

void sendCors() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
}

// Web root handler
void handleRoot() {
  server.send(200, "text/html; charset=utf-8", index_html);
}

// Tilt Servo ထိန်းချုပ်မှု
void handleServo() {
  if (server.hasArg("pos")) {
    int pos = constrain(server.arg("pos").toInt(), TILT_MIN, TILT_MAX);
    tiltServo.write(pos);
    sendCors();
    server.send(200, "text/plain", String(pos));
  } else {
    sendCors();
    server.send(400, "text/plain", "Bad Request");
  }
}

// Single Shot Firing စနစ် (150ms Pulse)
void handleFire() {
  sendCors();
  if (hasFired && millis() - lastFireMs < FIRE_COOLDOWN_MS) {
    server.send(429, "text/plain", "Cooldown");
    return;
  }
  Serial.println("-> Firing Single Shot!");
  digitalWrite(FIRE_PIN, HIGH);  // MOSFET ဖွင့်မည်
  delay(FIRE_PULSE_MS);
  digitalWrite(FIRE_PIN, LOW);   // MOSFET ပိတ်မည်
  lastFireMs = millis();
  hasFired = true;
  server.send(200, "text/plain", "Fired");
}

// Latest distance as JSON: {"cm":42.3}, or {"cm":null} when nothing is
// in range.
void handleDistance() {
  sendCors();
  server.sendHeader("Cache-Control", "no-store");
  if (lastDistanceCm < 0) {
    server.send(200, "application/json", "{\"cm\":null}");
  } else {
    server.send(200, "application/json",
                "{\"cm\":" + String(lastDistanceCm, 1) + "}");
  }
}

void connectWiFi() {
  Serial.print("Connecting to ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Gun IP: http://");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("Not connected yet; will keep retrying.");
  }
}

void setup() {
  Serial.begin(115200);

  // Pin Modes
  pinMode(FIRE_PIN, OUTPUT);
  digitalWrite(FIRE_PIN, LOW); // စတင်ချိန်တွင် မီးခတ်မော်တာကို ပိတ်ထားမည်

  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  pinMode(ECHO_PIN, INPUT);

  // Servo Setup
  tiltServo.attach(SERVO_PIN);
  tiltServo.write(TILT_DEFAULT);

  // Join the car's AP with a fixed IP
  Serial.println("\n--- UGV GUN CONTROLLER INITIALIZED ---");
  WiFi.mode(WIFI_STA);
  WiFi.config(localIP, gateway, subnet);
  WiFi.setAutoReconnect(true);
  connectWiFi();

  // Web Server Routes
  server.on("/", handleRoot);
  server.on("/servo", handleServo);
  server.on("/fire", handleFire);
  server.on("/distance", handleDistance);

  server.begin();
  Serial.println("HTTP Server Started.");
}

unsigned long lastWiFiCheckMs = 0;

void loop() {
  server.handleClient();

  if (millis() - lastDistanceMs >= DIST_PERIOD_MS) {
    lastDistanceMs = millis();
    measureDistance();
  }

  // Rejoin if the car was off at boot or the link dropped
  if (millis() - lastWiFiCheckMs > 5000) {
    lastWiFiCheckMs = millis();
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("WiFi lost, reconnecting...");
      WiFi.disconnect();
      WiFi.begin(ssid, password);
    }
  }
}