// Runs on a PC, no hardware needed:
//   g++ -std=c++17 -Wall -Wextra -o /tmp/test_snow test/test_snow_depth.cpp && /tmp/test_snow
#include "../snow_depth.h"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
static void check(bool ok, const char* what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failures++;
}
static bool near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

// What a tilted sensor reads over a level surface: every ray shrinks in
// proportion to the remaining height, plus a constant sensor offset.
static void surface(float out[ZONES], float heightMm, float depthMm, float offsetMm) {
  for (int z = 0; z < ZONES; z++) {
    float bare = heightMm * (1.0f + 0.01f * z);
    out[z] = bare * (1.0f - depthMm / heightMm) + offsetMm;
  }
}

int main() {
  const float H = 400;
  float m[ZONES], m2[ZONES];

  { float v[] = {5, 1, 9}; check(near(median(v, 3), 5, 0), "median of odd count"); }
  { float v[] = {4, 1, 9, 6}; check(near(median(v, 4), 5, 0), "median of even count"); }

  Calibration cal;
  surface(m, H, 0, 0);
  check(computeDepth(m, cal, H).status == DEPTH_NO_ZERO, "no zero set is reported");

  // Zero on a 10 mm board, then bare paving and snow.
  surface(m, H, 10, 0);
  check(setZero(cal, m, 10, H), "zero accepted on a 10 mm board");
  for (float snow : {0.0f, 10.0f, 30.0f, 100.0f, 200.0f}) {
    surface(m, H, snow, 0);
    DepthResult r = computeDepth(m, cal, H);
    char label[60];
    snprintf(label, sizeof label, "%.0f mm of snow reads correctly", snow);
    check(r.status == DEPTH_OK && near(r.depthMm, snow, 0.5f), label);
  }

  // A constant sensor offset is removed by the second calibration step.
  Calibration off;
  surface(m, H, 10, 18);
  setZero(off, m, 10, H);
  surface(m2, H, 200, 18);
  check(!near(computeDepth(m2, off, H).depthMm, 200, 5), "offset matters before the span step");
  surface(m2, H, 100, 18);
  check(setSpan(off, m2, 100, H), "span accepted on a 100 mm block");
  check(near(off.offsetMm, 18, 0.5f), "span finds the offset");
  for (float snow : {0.0f, 30.0f, 200.0f}) {
    surface(m, H, snow, 18);
    check(near(computeDepth(m, off, H).depthMm, snow, 0.5f), "depth correct after the span step");
  }

  // Bad input must not quietly become a depth.
  surface(m, H, 50, 0);
  for (int z = 0; z < 50; z++) m[z] = NAN;
  check(computeDepth(m, cal, H).status == DEPTH_LOW_SIGNAL, "14 valid zones is low signal");
  check(std::isnan(computeDepth(m, cal, H).depthMm), "low signal gives no depth");
  { Calibration keep = cal; check(!setZero(keep, m, 0, H) && keep.zeroSet, "poor zero refused, old zero kept"); }

  for (int z = 0; z < ZONES; z++) m[z] = 25;
  check(computeDepth(m, cal, H).status == DEPTH_BLOCKED, "snow against the sensor is blocked");
  check(computeDepth(m, Calibration(), H).status == DEPTH_BLOCKED, "blocked is reported without a zero");

  { Calibration c; surface(m, H, 0, 0);
    check(!setZero(c, m, -1, H) && !setZero(c, m, 400, H), "impossible board thickness refused");
    check(!setSpan(c, m, 100, H), "span before zero refused");
    setZero(c, m, 0, H);
    check(!setSpan(c, m, 10, H), "span too close to zero refused");
    check(!setSpan(c, m, 100, H), "span with nothing under the sensor refused"); }

  // MaxBotix text format: R1234<CR>
  UltrasonicParser p;
  auto feed = [&p](const char* s) { int last = -1; while (*s) { int v = p.feed(*s++); if (v >= 0) last = v; } return last; };
  check(feed("R0550\r") == 550, "ultrasonic reading parsed");
  check(feed("50\rR0432\r") == 432, "starts mid-message safely");
  check(feed("R04x2\r") == -1, "corrupt ultrasonic reading ignored");
  check(feed("R04321\r") == -1, "overlong ultrasonic reading ignored");

  printf("%s\n", failures ? "SOME TESTS FAILED" : "all tests passed");
  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
