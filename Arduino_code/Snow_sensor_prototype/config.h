// Settings for the snow test. WiFi name and password go in secrets.h.
#pragma once

// Vertical distance from the laser to the bare paving. Measure it on your stand.
#define SENSOR_HEIGHT_MM 400

#define LOG_EVERY_MINUTES 10

// 1 while the clear window is in front of the laser, 0 when it is open. Only logged,
// so the two can be compared. Set the zero and span again after changing it.
#define WINDOW_FITTED 0

// Set to 1 once the MaxBotix MB7380 is wired. Its raw distance is then logged too.
#define ENABLE_ULTRASONIC 0
#define ULTRASONIC_SECONDS 60

// Laser burst: same settling time every round, because the sensor drifts as it warms.
#define LASER_HZ 5
#define LASER_SETTLE_MS 2000
#define LASER_FRAMES 30

// Pins on the FireBeetle 2 ESP32-E, matching the wiring table in the plan.
#define PIN_SDA 21
#define PIN_SCL 22
#define PIN_SD_CS 14  // SCK 18, MISO 19, MOSI 23
#define PIN_TEMPERATURE 4
#define PIN_ULTRASONIC_RX 16  // through the 10k/20k divider
#define PIN_ULTRASONIC_TX 17  // not wired

#define TIMEZONE "EET-2EEST,M3.5.0/3,M10.5.0/4"  // Finland
#define LOG_FILE "/snowlog.csv"
