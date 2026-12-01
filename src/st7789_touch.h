#pragma once
// Public CYD XPT2046 calibration ranges. LovyanGFX raw axes are swapped
// relative to XPT2046_Touchscreen rotation=1 (see docs/st7789-public-profile.md).
namespace st7789touch {
struct Point { int x,y; };
inline int scale(int value,int low,int high,int maximum){
 int mapped=((value-low)*maximum+(high-low)/2)/(high-low);
 return mapped<0?0:mapped>maximum?maximum:mapped;
}
inline Point map(int rawX,int rawY,bool rotated){
 Point p{scale(rawY,200,3700,319),scale(rawX,240,3800,239)};
 if(rotated){p.x=319-p.x;p.y=239-p.y;}
 return p;
}

// Logical 0° uses the former 180° orientation on ST7789.
inline Point screenPoint(int rawX, int rawY, int angle) {
  const auto base = map(rawX, rawY, angle != 180);
  if (angle == 90) return {base.y, 319 - base.x};
  if (angle == 270) return {239 - base.y, base.x};
  return base;
}
}
