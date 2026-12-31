// Turns laser zone distances into snow depth. No Arduino code in here, so the
// same file is tested on a PC (see test/test_snow_depth.cpp).
#pragma once
#include <algorithm>
#include <cmath>

const int ZONES = 64;
const int MIN_ZONES_FOR_DEPTH = 16;  // fewer usable zones than this: no depth
const int MIN_ZONES_FOR_CAL = 48;    // calibration needs a nearly full view
const float BLOCKED_BELOW_MM = 60;   // this close means snow or ice on the sensor
const float MIN_SPAN_MM = 50;        // smallest useful height step for the span

enum DepthStatus { DEPTH_OK, DEPTH_NO_ZERO, DEPTH_LOW_SIGNAL, DEPTH_BLOCKED };

inline const char* statusName(DepthStatus s) {
  switch (s) {
    case DEPTH_OK: return "OK";
    case DEPTH_NO_ZERO: return "NO_ZERO";
    case DEPTH_LOW_SIGNAL: return "LOW_SIGNAL";
    default: return "BLOCKED";
  }
}

struct Calibration {
  bool zeroSet = false;
  float boardMm = 0;             // board thickness used for the zero
  float offsetMm = 0;            // constant sensor offset, found by the span step
  float zeroReading[ZONES] = {}; // reading per zone on the board, NAN if unusable
};

struct DepthResult {
  DepthStatus status = DEPTH_LOW_SIGNAL;
  int validZones = 0;
  float depthMm = NAN;  // median of the zones
  float lowMm = NAN;    // 10th percentile, shows how uneven the surface is
  float highMm = NAN;   // 90th percentile
};

// Sorts the array in place. count must be at least 1.
inline float median(float* v, int count) {
  std::sort(v, v + count);
  return count % 2 ? v[count / 2] : (v[count / 2 - 1] + v[count / 2]) / 2;
}

inline int countValid(const float* mm) {
  int n = 0;
  for (int z = 0; z < ZONES; z++) if (!std::isnan(mm[z])) n++;
  return n;
}

// The board is level on the paving and fills the view.
inline bool setZero(Calibration& cal, const float mm[ZONES], float boardMm, float sensorHeightMm) {
  if (!(boardMm >= 0 && boardMm < sensorHeightMm / 2)) return false;
  if (countValid(mm) < MIN_ZONES_FOR_CAL) return false;
  cal.zeroSet = true;
  cal.boardMm = boardMm;
  cal.offsetMm = 0;
  std::copy(mm, mm + ZONES, cal.zeroReading);
  return true;
}

// Second, optional step: a block of known height fills the view. Two known
// heights reveal the constant offset that one height cannot.
inline bool setSpan(Calibration& cal, const float mm[ZONES], float blockMm, float sensorHeightMm) {
  if (!cal.zeroSet || !(blockMm >= cal.boardMm + MIN_SPAN_MM && blockMm < sensorHeightMm)) return false;
  float offsets[ZONES];
  int n = 0;
  for (int z = 0; z < ZONES; z++) {
    if (std::isnan(mm[z]) || std::isnan(cal.zeroReading[z])) continue;
    float bare = (cal.zeroReading[z] - mm[z]) * sensorHeightMm / (blockMm - cal.boardMm);
    offsets[n++] = cal.zeroReading[z] - bare * (1 - cal.boardMm / sensorHeightMm);
  }
  if (n < MIN_ZONES_FOR_CAL) return false;
  float offset = median(offsets, n);
  if (std::fabs(offset) > 60) return false;  // far beyond a sensor offset: wrong block or height
  cal.offsetMm = offset;
  return true;
}

// Every ray to a level surface shortens in proportion to the height left, so
// depth = height * (1 - distance / bare distance). The tilt angle cancels out.
inline DepthResult computeDepth(const float mm[ZONES], const Calibration& cal, float sensorHeightMm) {
  DepthResult r;
  r.validZones = countValid(mm);

  int tooClose = 0;
  for (int z = 0; z < ZONES; z++) if (!std::isnan(mm[z]) && mm[z] < BLOCKED_BELOW_MM) tooClose++;
  if (tooClose >= ZONES / 2) { r.status = DEPTH_BLOCKED; return r; }
  if (r.validZones < MIN_ZONES_FOR_DEPTH) return r;
  if (!cal.zeroSet) { r.status = DEPTH_NO_ZERO; return r; }

  float depths[ZONES];
  int n = 0;
  for (int z = 0; z < ZONES; z++) {
    if (std::isnan(mm[z]) || std::isnan(cal.zeroReading[z])) continue;
    float bare = (cal.zeroReading[z] - cal.offsetMm) / (1 - cal.boardMm / sensorHeightMm);
    if (bare <= 0) continue;
    depths[n++] = sensorHeightMm * (1 - (mm[z] - cal.offsetMm) / bare);
  }
  if (n < MIN_ZONES_FOR_DEPTH) return r;
  r.status = DEPTH_OK;
  r.depthMm = median(depths, n);  // also sorts
  r.lowMm = depths[(n - 1) / 10];
  r.highMm = depths[(n - 1) * 9 / 10];
  return r;
}

// Reads the MaxBotix serial text, "R" + four digits + carriage return.
class UltrasonicParser {
 public:
  // Returns the distance in mm when a reading is complete, otherwise -1.
  int feed(char c) {
    if (c == 'R') { digits_ = 0; value_ = 0; return -1; }
    if (digits_ < 0) return -1;
    if (c >= '0' && c <= '9' && digits_ < 4) { value_ = value_ * 10 + (c - '0'); digits_++; return -1; }
    int result = (c == '\r' && digits_ == 4) ? value_ : -1;
    digits_ = -1;
    return result;
  }
 private:
  int digits_ = -1;  // -1: waiting for the next "R"
  int value_ = 0;
};
