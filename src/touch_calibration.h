#pragma once
// Touch calibration: raw XPT2046 readings -> screen pixels, measured on the device.
//
// The fit maps raw (x, y) to the 320x240 frame of the 0° orientation ("frame 0"):
//   X = a*rx + b*ry + c,  Y = d*rx + e*ry + f   (least squares over five taps)
// Other orientations follow from frame 0 the way the built-in mappings do (180° flips both
// axes, 90° / 270° turn it), so one calibration serves every rotation. Without one, main.cpp
// keeps the built-in mapping of each panel. Kept in NVS "cyd" (cleared by a factory reset);
// not part of the configuration backup, since it belongs to this panel.
#include <Arduino.h>
#include <Preferences.h>
#include <math.h>

namespace touchCal {
struct Fit { float a, b, c, d, e, f; };  // no member defaults: an aggregate in C++11
struct Point { int x, y; };
static Fit fit = {0, 0, 0, 0, 0, 0};
static bool valid = false;
constexpr int POINTS = 5;
constexpr const char *KEY = "touchCal";

inline void load(Preferences &prefs) {
  valid = prefs.getBytesLength(KEY) == sizeof(Fit) && prefs.getBytes(KEY, &fit, sizeof(Fit)) == sizeof(Fit) &&
          isfinite(fit.a) && isfinite(fit.f);
}
inline bool save(Preferences &prefs, const Fit &next) {
  if (prefs.putBytes(KEY, &next, sizeof(Fit)) != sizeof(Fit)) return false;
  fit = next;
  valid = true;
  return true;
}
inline bool stored(Preferences &prefs) { return prefs.isKey(KEY); }

// Screen point at `angle` <-> frame 0 (see the header).
inline Point toScreen(float x0, float y0, int angle) {
  const int x = constrain(lroundf(x0), 0L, 319L), y = constrain(lroundf(y0), 0L, 239L);
  if (angle == 180) return {319 - x, 239 - y};
  if (angle == 90) return {y, 319 - x};
  if (angle == 270) return {239 - y, x};
  return {x, y};
}
inline Point toFrame0(int sx, int sy, int angle) {
  if (angle == 180) return {319 - sx, 239 - sy};
  if (angle == 90) return {319 - sy, sx};
  if (angle == 270) return {sy, 239 - sx};
  return {sx, sy};
}
inline Point screen(int rawX, int rawY, int angle) {
  return toScreen(fit.a * rawX + fit.b * rawY + fit.c, fit.d * rawX + fit.e * rawY + fit.f, angle);
}

// Least squares through the samples (raw -> frame 0). False when the taps do not determine a
// mapping (all on a line). rms: the remaining error in pixels.
inline bool solve(const float raw[][2], const float target[][2], int n, Fit &out, float &rms) {
  // Normal equations: [Sxx Sxy Sx; Sxy Syy Sy; Sx Sy n] * (a b c) = (SxX SyX SX), same for Y.
  double m[3][3] = {}, vx[3] = {}, vy[3] = {};
  for (int i = 0; i < n; ++i) {
    const double r[3] = {raw[i][0], raw[i][1], 1};
    for (int j = 0; j < 3; ++j) {
      for (int k = 0; k < 3; ++k) m[j][k] += r[j] * r[k];
      vx[j] += r[j] * target[i][0];
      vy[j] += r[j] * target[i][1];
    }
  }
  const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                     m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
  if (fabs(det) < 1e-6) return false;
  auto cramer = [&](const double v[3], double out3[3]) {
    for (int col = 0; col < 3; ++col) {
      double t[3][3];
      for (int j = 0; j < 3; ++j)
        for (int k = 0; k < 3; ++k) t[j][k] = k == col ? v[j] : m[j][k];
      out3[col] = (t[0][0] * (t[1][1] * t[2][2] - t[1][2] * t[2][1]) - t[0][1] * (t[1][0] * t[2][2] - t[1][2] * t[2][0]) +
                   t[0][2] * (t[1][0] * t[2][1] - t[1][1] * t[2][0])) / det;
    }
  };
  double px[3], py[3];
  cramer(vx, px);
  cramer(vy, py);
  out = {float(px[0]), float(px[1]), float(px[2]), float(py[0]), float(py[1]), float(py[2])};
  double sum = 0;
  for (int i = 0; i < n; ++i) {
    const double dx = out.a * raw[i][0] + out.b * raw[i][1] + out.c - target[i][0];
    const double dy = out.d * raw[i][0] + out.e * raw[i][1] + out.f - target[i][1];
    sum += dx * dx + dy * dy;
  }
  rms = sqrt(sum / n);
  return true;
}
}  // namespace touchCal
