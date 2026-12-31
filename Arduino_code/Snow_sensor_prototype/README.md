# Snow sensor prototype

Logging code for the first snow test. A multi-zone laser (VL53L8CX) sits 40 cm above the paving, tilted 25° away from its post. Every 10 minutes the ESP32 measures snow depth and saves it to a microSD card.

**Status:** it compiles, and the depth calculation passes its tests on a PC. It has not run on real hardware yet.

It does not send anything to the weather station website, which has no snow field.

## Install

1. In the Arduino IDE, install the **esp32 by Espressif** boards package, version 3.x (built with 3.2.1), and choose the board **FireBeetle 2 ESP32-E**.
2. Install these libraries from the Library Manager:
   - STM32duino VL53L8CX 2.1.0
   - OneWire 2.3.8
   - DallasTemperature 4.1.0
3. Copy `secrets.example.h` to `secrets.h` and enter your WiFi name and password. Git ignores that file.
4. Measure the height from the laser straight down to the paving and set `SENSOR_HEIGHT_MM` in `config.h`.
5. Upload, then open the Serial Monitor at 115200 baud. It prints the address of the sensor's web page.

Pins are listed in `config.h`.

## Calibrate

Do this in dim light on bare, level paving, using the web page. Install the pole's ground base first: the zones nearest the pole can see its rim, which should be level with the paving.

1. **Zero:** lay a flat white board of about 50 × 50 cm against the post so that it fills the laser's view. Enter its thickness and press **Set zero**. The board is white because the laser may read dark paving and white snow differently.
2. **Span:** put a white-topped block of the same size in its place, about 100 mm high in total. Enter the height and press **Set span**. This finds the sensor's constant error.

Repeat both after changing the height, the tilt or the window. Repeating the zero clears the span. The calibration survives a power cut.

Bare paving should then read close to 0. If dark paving reads differently from the white board, note by how much, because that is one of the things the test is for.

## Reading the log

Download `snowlog.csv` from the web page or take it from the card.

| Column | Meaning |
| --- | --- |
| `time` | Finnish time; empty until the clock has been set over WiFi |
| `status` | See below |
| `depth_mm` | Snow depth, the median of all usable zones |
| `low_mm`, `high_mm` | 10th and 90th percentile, showing how uneven the snow is |
| `ambient` | Background light, to compare day with night |
| `window` | 1 if the clear window was fitted, from `config.h` |
| `d00`–`d63` | Raw distance per zone in mm; empty if unreliable |
| `n00`–`n63` | Good frames per zone, out of 30 |

| Status | Meaning |
| --- | --- |
| `OK` | Depth is valid |
| `NO_ZERO` | Calibrate first |
| `LOW_SIGNAL` | Fewer than 16 of 64 zones usable, for example in bright sun |
| `BLOCKED` | At least half the zones read under 6 cm: snow or ice on the sensor, or the sensor is buried |
| `LASER_ERROR` | The laser did not answer; check the wiring |

Raw distances are always saved, so depth can be recalculated later.

## Testing with and without the window

The housing can hold a thin clear window in front of the laser. It keeps moisture out, but light reflecting off it can distort readings at this short range.

1. Test indoors without the window, with `WINDOW_FITTED` at 0.
2. Fit the window, set `WINDOW_FITTED` to 1, upload, and calibrate again.
3. Repeat the same board heights and compare. The log's `window` column tells the two apart.

If the window makes readings worse, the sensor's own crosstalk calibration is the next thing to try. The code does not include it yet.

## Ultrasonic comparison

When the MaxBotix MB7380 is wired, set `ENABLE_ULTRASONIC` to 1. Its raw distance then appears in `ultrasonic_mm`. Each round takes about a minute longer.

## Good to know

- The web page has no password. Use it only on your own network.
- The page does not respond while a measurement is running.
- If the code hangs for two minutes, the ESP32 restarts itself.

## Test the calculation on a PC

```
g++ -std=c++17 -Wall -Wextra -o /tmp/test_snow test/test_snow_depth.cpp && /tmp/test_snow
```
