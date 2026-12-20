// Camera-free firmware for the ESP32-CAM robot car.
//
// Use this while the camera is broken or unplugged. The full sketch
// (ESP32_Camera_4WD_Robot_Car_OV3660_V3) starts the camera first and stops
// if it fails, so the WiFi never comes up. This one never touches the
// camera: it only starts the WiFi AP and the drive/light commands.
//
// Same network and same API as the full sketch, so the laptop UI, the gun
// (which joins this AP at 192.168.4.2) and the bridge keep working:
//   WiFi AP  "ESP32-CAM Robot", no password, car at 192.168.4.1
//   port 80  /go /back /left /right /stop /ledon /ledoff
// Not here: port 81 /stream and /capture -- there is no video.
//
// Board: AI Thinker ESP32-CAM (esp32 by Espressif, tested against 3.x).

#include <WiFi.h>
#include <WebServer.h>
#include "driver/ledc.h"

const char* ssid = "ESP32-CAM Robot";
const char* password = "";

// Motor driver pins, PWM timer/channels and speed: the same as the full
// sketch's app_httpd.cpp, so the car drives the same way.
#define LEFT_M0  13
#define LEFT_M1  12
#define RIGHT_M0 14
#define RIGHT_M1 15
#define MOTOR_SPEED 150   // PWM duty, 0-255

#define FLASH_LED 4       // white flash LED: /ledon, /ledoff
#define STATUS_LED 33     // small red LED on the back, on (LOW) once ready

WebServer server(80);

// ---------------- motors ----------------
const ledc_channel_t MOTOR_CH[4] = {
  LEDC_CHANNEL_4, LEDC_CHANNEL_5, LEDC_CHANNEL_6, LEDC_CHANNEL_7
};
const int MOTOR_PIN[4] = { LEFT_M0, LEFT_M1, RIGHT_M0, RIGHT_M1 };

void motorsSetup() {
  ledc_timer_config_t timer = {};
  timer.speed_mode = LEDC_LOW_SPEED_MODE;
  timer.duty_resolution = LEDC_TIMER_8_BIT;
  timer.timer_num = LEDC_TIMER_1;
  timer.freq_hz = 2000;
  timer.clk_cfg = LEDC_AUTO_CLK;
  ledc_timer_config(&timer);

  for (int i = 0; i < 4; i++) {
    ledc_channel_config_t ch = {};
    ch.gpio_num = MOTOR_PIN[i];
    ch.speed_mode = LEDC_LOW_SPEED_MODE;
    ch.channel = MOTOR_CH[i];
    ch.intr_type = LEDC_INTR_DISABLE;
    ch.timer_sel = LEDC_TIMER_1;
    ch.duty = 0;
    ch.hpoint = 0;
    ledc_channel_config(&ch);
  }
}

// Duties in pin order: LEFT_M0, LEFT_M1, RIGHT_M0, RIGHT_M1.
void setMotors(int lm0, int lm1, int rm0, int rm1) {
  const int duty[4] = { lm0, lm1, rm0, rm1 };
  for (int i = 0; i < 4; i++) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, MOTOR_CH[i], duty[i]);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, MOTOR_CH[i]);
  }
}

void robotStop()  { setMotors(0, 0, 0, 0); }
void robotFwd()   { setMotors(0, MOTOR_SPEED, 0, MOTOR_SPEED); }
void robotBack()  { setMotors(MOTOR_SPEED, 0, MOTOR_SPEED, 0); }
void robotRight() { setMotors(0, MOTOR_SPEED, MOTOR_SPEED, 0); }
void robotLeft()  { setMotors(MOTOR_SPEED, 0, 0, MOTOR_SPEED); }

// ---------------- web ----------------
// Like the full sketch, a drive command runs until /stop arrives.
void reply() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "text/html", "OK");
}

// Hold a button to drive, release to stop -- for a phone with no laptop.
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Robot (no camera)</title>
<style>
body{font-family:sans-serif;text-align:center;background:#1e242b;color:#fff;margin:20px}
.pad{display:grid;grid-template-columns:repeat(3,90px);gap:10px;justify-content:center;margin:20px 0}
button{height:90px;font-size:16px;border:0;border-radius:10px;background:#3b82f6;color:#fff;touch-action:none}
button.stop{background:#ef4444}.light{width:140px;height:50px;background:#6b7280;margin:5px}
</style></head><body>
<h2>Robot car (no camera)</h2>
<div class="pad">
<span></span><button data-cmd="go">Forward</button><span></span>
<button data-cmd="left">Left</button><button class="stop" data-tap="stop">Stop</button><button data-cmd="right">Right</button>
<span></span><button data-cmd="back">Back</button><span></span>
</div>
<button class="light" data-tap="ledon">Light ON</button><button class="light" data-tap="ledoff">Light OFF</button>
<script>
function send(c){fetch('/'+c+'?'+Date.now()).catch(function(){});}
document.querySelectorAll('[data-cmd]').forEach(function(b){
  b.onpointerdown=function(){send(b.dataset.cmd);};
  b.onpointerup=b.onpointerleave=b.onpointercancel=function(){send('stop');};
});
document.querySelectorAll('[data-tap]').forEach(function(b){
  b.onclick=function(){send(b.dataset.tap);};
});
</script></body></html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println("--- Robot car, NO CAMERA build ---");

  motorsSetup();
  robotStop();

  pinMode(FLASH_LED, OUTPUT);
  digitalWrite(FLASH_LED, LOW);
  pinMode(STATUS_LED, OUTPUT);
  digitalWrite(STATUS_LED, HIGH);   // off until ready

  WiFi.softAP(ssid, password);
  Serial.print("AP IP address: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", []() { server.send(200, "text/html", INDEX_HTML); });
  server.on("/go",     []() { robotFwd();   Serial.println("Go");    reply(); });
  server.on("/back",   []() { robotBack();  Serial.println("Back");  reply(); });
  server.on("/left",   []() { robotLeft();  Serial.println("Left");  reply(); });
  server.on("/right",  []() { robotRight(); Serial.println("Right"); reply(); });
  server.on("/stop",   []() { robotStop();  Serial.println("Stop");  reply(); });
  server.on("/ledon",  []() { digitalWrite(FLASH_LED, HIGH); reply(); });
  server.on("/ledoff", []() { digitalWrite(FLASH_LED, LOW);  reply(); });
  server.begin();

  Serial.print("Ready (no camera). Open http://");
  Serial.println(WiFi.softAPIP());
  digitalWrite(STATUS_LED, LOW);    // red LED on = ready
}

void loop() {
  server.handleClient();
}
