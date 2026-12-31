/*
  Snow depth logger for the laser test.
  ESP32 (FireBeetle 2 ESP32-E) + VL53L8CX + DS18B20 + microSD, on USB power.
  Needs the Arduino ESP32 core 3.x. See README.md for libraries and calibration.
*/
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <time.h>
#include <esp_task_wdt.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <vl53l8cx.h>
#include "config.h"
#include "secrets.h"
#include "snow_depth.h"

struct LaserBurst {
  bool ok = false;
  float mm[ZONES];           // median per zone, NAN if fewer than half the frames were valid
  uint8_t validFrames[ZONES];
  float ambient = NAN;       // background light, in the sensor's own units
  float reflectance = NAN;   // percent
  int chipTempC = 0;
};

VL53L8CX laser(&Wire, -1);
OneWire oneWire(PIN_TEMPERATURE);
DallasTemperature thermometer(&oneWire);
WebServer server(80);
Preferences store;
Calibration cal;

bool laserReady = false;
bool sdReady = false;
String lastSummary = "No reading yet.";
time_t lastSlot = -1;

// ---------- laser ----------

bool startLaser() {
  // The ST library waits forever for a missing sensor, so check it answers first.
  Wire.beginTransmission(0x29);
  if (Wire.endTransmission() != 0) return false;
  return laser.begin() == 0 && laser.init() == 0 &&
         laser.set_resolution(VL53L8CX_RESOLUTION_8X8) == 0 &&
         // Continuous mode ranges more accurately than the default (5 ms pulses).
         laser.set_ranging_mode(VL53L8CX_RANGING_MODE_CONTINUOUS) == 0 &&
         laser.set_ranging_frequency_hz(LASER_HZ) == 0;
}

LaserBurst measureLaser() {
  static float samples[ZONES][LASER_FRAMES];  // too big for the stack
  static VL53L8CX_ResultsData data;
  LaserBurst burst;
  std::fill(burst.mm, burst.mm + ZONES, NAN);
  std::fill(burst.validFrames, burst.validFrames + ZONES, 0);

  if (!laserReady) laserReady = startLaser();
  if (!laserReady || laser.start_ranging() != 0) {
    laserReady = false;  // set up again next time
    return burst;
  }

  double ambientSum = 0, reflectanceSum = 0;
  int frames = 0, reflectanceCount = 0;
  const uint32_t begun = millis();
  const uint32_t limit = LASER_SETTLE_MS + 3000UL * LASER_FRAMES / LASER_HZ;
  while (frames < LASER_FRAMES && millis() - begun < limit) {
    uint8_t ready = 0;
    if (laser.check_data_ready(&ready) != 0) break;
    if (!ready) { delay(5); continue; }
    if (laser.get_ranging_data(&data) != 0) break;
    if (millis() - begun < LASER_SETTLE_MS) continue;
    for (int z = 0; z < ZONES; z++) {
      ambientSum += data.ambient_per_spad[z];
      uint8_t status = data.target_status[z];
      // 5 = valid. 9 = valid with a large pulse, less certain, but likely when a
      // zone sees sloping ground (ST user manual UM3109).
      if (data.nb_target_detected[z] == 0 || (status != 5 && status != 9)) continue;
      samples[z][burst.validFrames[z]++] = data.distance_mm[z];
      reflectanceSum += data.reflectance[z];
      reflectanceCount++;
    }
    burst.chipTempC = data.silicon_temp_degc;
    frames++;
  }
  laser.stop_ranging();

  if (frames < LASER_FRAMES) { laserReady = false; return burst; }
  for (int z = 0; z < ZONES; z++)
    if (burst.validFrames[z] >= LASER_FRAMES / 2) burst.mm[z] = median(samples[z], burst.validFrames[z]);
  burst.ambient = ambientSum / (frames * ZONES);
  if (reflectanceCount) burst.reflectance = reflectanceSum / reflectanceCount;
  burst.ok = true;
  return burst;
}

// ---------- other sensors ----------

float readTemperature() {
  thermometer.requestTemperatures();
  float c = thermometer.getTempCByIndex(0);
  return c <= -127 || c == 85 ? NAN : c;  // the probe's "missing" and "not ready" values
}

#if ENABLE_ULTRASONIC
// Median distance in mm over the listening time, NAN if there were too few readings.
float measureUltrasonic() {
  static float readings[ULTRASONIC_SECONDS * 10];
  const int room = ULTRASONIC_SECONDS * 10;
  UltrasonicParser parser;
  int n = 0;
  while (Serial2.available()) Serial2.read();
  const uint32_t begun = millis();
  while (millis() - begun < ULTRASONIC_SECONDS * 1000UL) {
    while (Serial2.available()) {
      int mm = parser.feed(Serial2.read());
      if (mm >= 0 && n < room) readings[n++] = mm;
    }
    delay(5);
  }
  return n >= 10 ? median(readings, n) : NAN;
}
#endif

// ---------- time and logging ----------

bool clockSet() { return time(nullptr) > 1700000000; }

String timestamp() {
  if (!clockSet()) return "";
  time_t now = time(nullptr);
  struct tm local;
  localtime_r(&now, &local);
  char text[32];
  strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%S%z", &local);
  return text;
}

String number(float v, int decimals) { return std::isnan(v) ? String("") : String(v, decimals); }

bool appendLog(const String& line) {
  if (!sdReady) sdReady = SD.begin(PIN_SD_CS);
  if (!sdReady) return false;
  bool isNew = !SD.exists(LOG_FILE);
  File f = SD.open(LOG_FILE, FILE_APPEND);
  if (!f) { SD.end(); sdReady = false; return false; }
  size_t expected = line.length() + 2, written = 0;
  if (isNew) {
    f.print("time,uptime_s,status,depth_mm,low_mm,high_mm,valid_zones,air_c,chip_c,"
            "ambient,reflectance_pct,ultrasonic_mm,height_mm,zero_board_mm,offset_mm,window");
    for (int z = 0; z < ZONES; z++) f.printf(",d%02d", z);
    for (int z = 0; z < ZONES; z++) f.printf(",n%02d", z);
    f.println();
  }
  written = f.println(line);
  f.close();
  if (written != expected) { SD.end(); sdReady = false; return false; }
  return true;
}

void takeReading() {
  LaserBurst burst = measureLaser();
  DepthResult depth = computeDepth(burst.mm, cal, SENSOR_HEIGHT_MM);
  const char* status = burst.ok ? statusName(depth.status) : "LASER_ERROR";
  float airC = readTemperature();
  float ultrasonicMm = NAN;
#if ENABLE_ULTRASONIC
  ultrasonicMm = measureUltrasonic();
#endif

  String line;
  line.reserve(900);
  line += timestamp() + "," + String(millis() / 1000) + "," + status + ",";
  line += number(depth.depthMm, 1) + "," + number(depth.lowMm, 1) + "," + number(depth.highMm, 1) + ",";
  line += String(depth.validZones) + "," + number(airC, 2) + ",";
  line += (burst.ok ? String(burst.chipTempC) : String("")) + ",";
  line += number(burst.ambient, 1) + "," + number(burst.reflectance, 1) + "," + number(ultrasonicMm, 0) + ",";
  line += String(SENSOR_HEIGHT_MM) + ",";
  line += (cal.zeroSet ? String(cal.boardMm, 1) : String("")) + "," + String(cal.offsetMm, 1);
  line += "," + String(WINDOW_FITTED);
  for (int z = 0; z < ZONES; z++) line += "," + number(burst.mm[z], 1);
  for (int z = 0; z < ZONES; z++) line += "," + String(burst.validFrames[z]);

  bool saved = appendLog(line);
  lastSummary = (clockSet() ? timestamp() : String("Clock not set")) + "\nStatus: " + status +
                "\nSnow depth: " + (std::isnan(depth.depthMm) ? String("-") : String(depth.depthMm / 10, 1) + " cm") +
                "\nUsable zones: " + depth.validZones + " of 64" +
                "\nAir: " + (std::isnan(airC) ? String("no probe") : String(airC, 1) + " C") +
                "\nmicroSD: " + (saved ? "saved" : "NOT SAVED, check the card");
  Serial.println(lastSummary);
  Serial.println();
}

// ---------- calibration ----------

void saveCalibration() { store.putBytes("cal", &cal, sizeof cal); }

void loadCalibration() {
  Calibration saved;
  if (store.getBytesLength("cal") == sizeof saved && store.getBytes("cal", &saved, sizeof saved) == sizeof saved)
    cal = saved;
}

String calibrate(bool span, float mm) {
  LaserBurst burst = measureLaser();
  if (!burst.ok) return "Laser not answering. Nothing changed.";
  bool ok = span ? setSpan(cal, burst.mm, mm, SENSOR_HEIGHT_MM) : setZero(cal, burst.mm, mm, SENSOR_HEIGHT_MM);
  if (!ok)
    return String("Not accepted, nothing changed. Usable zones: ") + countValid(burst.mm) +
           " of 64 (48 needed). Check that the board fills the view and the thickness is right.";
  saveCalibration();
  return span ? "Span saved. Sensor offset: " + String(cal.offsetMm, 1) + " mm." : String("Zero saved.");
}

// ---------- web page ----------

void sendPage(const String& message = "") {
  String page = F("<!doctype html><meta name=viewport content='width=device-width'><title>Snow sensor</title>"
                  "<style>body{font:18px sans-serif;max-width:32em;margin:1em auto;padding:0 1em}"
                  "input,button{font:inherit;padding:.3em}input{width:5em}</style><h1>Snow sensor</h1>");
  if (message.length()) page += "<p><b>" + message + "</b></p>";
  page += "<pre>" + lastSummary + "</pre>";
  page += cal.zeroSet ? "<p>Zero set on a " + String(cal.boardMm, 1) + " mm board, offset " + String(cal.offsetMm, 1) + " mm.</p>"
                      : String("<p><b>Zero not set.</b></p>");
  page += F("<form method=post action=/measure><button>Measure now</button></form>"
            "<p><a href=/data.csv>Download data</a></p><h2>Calibrate</h2>"
            "<form method=post action=/zero>1. White board on bare paving, thickness "
            "<input name=mm type=number step=0.1 min=0 required> mm <button>Set zero</button></form>"
            "<form method=post action=/span>2. White-topped block, total height "
            "<input name=mm type=number step=0.1 min=50 required> mm <button>Set span</button></form>"
            "<p>Each takes about 10 seconds.</p>");
  server.send(200, "text/html; charset=utf-8", page);
}

void handleCalibrate(bool span) {
  if (!server.hasArg("mm") || !server.arg("mm").length()) { sendPage("Enter a thickness in mm."); return; }
  sendPage(calibrate(span, server.arg("mm").toFloat()));
}

void sendData() {
  File f = sdReady ? SD.open(LOG_FILE) : File();
  if (!f) { server.send(404, "text/plain", "No data on the microSD card yet."); return; }
  server.sendHeader("Content-Disposition", "attachment; filename=snowlog.csv");
  server.streamFile(f, "text/csv");
  f.close();
}

// ---------- main ----------

void setup() {
  Serial.begin(115200);

  // Restart if anything hangs for two minutes, so an unattended test keeps going.
  esp_task_wdt_config_t watchdog = {};
  watchdog.timeout_ms = 120000;
  watchdog.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&watchdog) == ESP_ERR_INVALID_STATE) esp_task_wdt_init(&watchdog);
  esp_task_wdt_add(nullptr);

  store.begin("snow");
  loadCalibration();
  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  thermometer.begin();
  sdReady = SD.begin(PIN_SD_CS);
#if ENABLE_ULTRASONIC
  Serial2.begin(9600, SERIAL_8N1, PIN_ULTRASONIC_RX, PIN_ULTRASONIC_TX);
#endif

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);
  configTzTime(TIMEZONE, "pool.ntp.org");
  for (int i = 0; i < 40 && !(WiFi.status() == WL_CONNECTED && clockSet()); i++) delay(500);

  server.on("/", HTTP_GET, []() { sendPage(); });
  server.on("/data.csv", HTTP_GET, sendData);
  server.on("/measure", HTTP_POST, []() { takeReading(); sendPage(); });
  server.on("/zero", HTTP_POST, []() { handleCalibrate(false); });
  server.on("/span", HTTP_POST, []() { handleCalibrate(true); });
  server.begin();
  if (WiFi.status() == WL_CONNECTED) Serial.println("Open http://" + WiFi.localIP().toString());
  else Serial.println("No WiFi. Logging to microSD without clock time until it connects.");
}

void loop() {
  esp_task_wdt_reset();
  server.handleClient();
  // On the clock (10:00, 10:10...) once the time is known, so ruler readings are easy to match.
  time_t seconds = clockSet() ? time(nullptr) : millis() / 1000;
  time_t slot = seconds / (LOG_EVERY_MINUTES * 60);
  if (slot != lastSlot) {
    lastSlot = slot;
    takeReading();
  }
  delay(2);
}
