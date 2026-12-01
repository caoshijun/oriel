#pragma once
#include <LovyanGFX.hpp>
#include "edge_coverage.h"

namespace ui {
class GlyphFallbackFont : public lgfx::IFont {
public:
  GlyphFallbackFont(const lgfx::IFont &primary, const lgfx::IFont &fallback)
      : primary_(primary), fallback_(fallback) {}
  font_type_t getType() const override { return primary_.getType(); }
  void getDefaultMetric(lgfx::FontMetrics *metrics) const override {
    primary_.getDefaultMetric(metrics);
  }
  bool updateFontMetric(lgfx::FontMetrics *metrics, uint16_t code) const override {
    return primary_.updateFontMetric(metrics,code) || fallback_.updateFontMetric(metrics,code);
  }
  size_t drawChar(lgfx::LGFXBase *gfx, int32_t x, int32_t y, uint16_t code,
                  const lgfx::TextStyle *style, lgfx::FontMetrics *metrics,
                  int32_t &filledX) const override {
    auto probe = *metrics;
    if (primary_.updateFontMetric(&probe,code))
      return primary_.drawChar(gfx,x,y,code,style,metrics,filledX);
    fallback_.getDefaultMetric(&probe);
    fallback_.updateFontMetric(&probe,code);
    return fallback_.drawChar(gfx,x,y,code,style,&probe,filledX);
  }
private:
  const lgfx::IFont &primary_, &fallback_;
};

class AntialiasFont : public lgfx::IFont {
public:
  AntialiasFont(const lgfx::IFont &source, int nominal) : source_(source), nominal_(nominal) {}
  font_type_t getType() const override { return source_.getType(); }
  void getDefaultMetric(lgfx::FontMetrics *metrics) const override { source_.getDefaultMetric(metrics); }
  bool updateFontMetric(lgfx::FontMetrics *metrics, uint16_t code) const override {
    return source_.updateFontMetric(metrics, code);
  }
  size_t drawChar(lgfx::LGFXBase *gfx, int32_t x, int32_t y, uint16_t code,
                  const lgfx::TextStyle *style, lgfx::FontMetrics *metrics,
                  int32_t &filledX) const override {
    const auto advance = source_.drawChar(gfx,x,y,code,style,metrics,filledX);
    const bool han = (code >= 0x3400 && code <= 0x9fff) || (code >= 0xf900 && code <= 0xfaff);
    if (!han || nominal_ * style->size_y <= 12 || style->fore_rgb888 == style->back_rgb888)
      return advance;

    constexpr int pad = 6, canvas = 64;
    const int left = min(0, int(floorf(metrics->x_offset * style->size_x)));
    const int right = max(int(advance), int(ceilf((metrics->x_offset + metrics->width) * style->size_x)));
    const int height = ceilf(metrics->height * style->size_y);
    if (left < -pad+1 || right+pad+1 >= canvas || height+pad+1 >= canvas ||
        y >= gfx->height() || y + height <= 0 || right <= left) return advance;

    // All screen drawing runs on the loop task. Reuse one small glyph mask.
    static lgfx::LGFX_Sprite mask;
    if (!mask.getBuffer()) {
      mask.setColorDepth(1);
      if (!mask.createSprite(canvas,canvas)) return advance;
    }
    mask.fillSprite(0);
    auto mono = *style;
    mono.fore_rgb888 = 0xffffff;
    mono.back_rgb888 = 0;
    auto maskMetrics = *metrics;
    int32_t maskFilled = 0;
    source_.drawChar(&mask,pad,pad,code,&mono,&maskMetrics,maskFilled);

    uint64_t rows[canvas] = {};
    for (int row = pad-1; row <= pad+height; ++row)
      for (int col = pad+left-1; col <= pad+right; ++col)
        if (mask.readPixelValue(col,row)) rows[row] |= uint64_t(1) << col;

    const uint32_t light = edgeCoverage::blend(style->back_rgb888,style->fore_rgb888,4);
    const uint32_t dark = edgeCoverage::blend(style->back_rgb888,style->fore_rgb888,12);
    gfx->startWrite();
    for (int row = 0; row < height; ++row) {
      if (y + row < 0 || y + row >= gfx->height()) continue;
      const int sy = row + pad;
      for (int col = left; col < right; ++col) {
        const uint64_t bit = uint64_t(1) << (col + pad);
        const bool on = rows[sy] & bit;
        const auto alpha = edgeCoverage::corner(on, rows[sy] & (bit >> 1), rows[sy] & (bit << 1),
                                               rows[sy-1] & bit, rows[sy+1] & bit);
        if (alpha == 4 || alpha == 12) {
          gfx->setColor(alpha == 4 ? light : dark);
          gfx->writeFillRect(x+col,y+row,1,1);
        }
      }
    }
    gfx->endWrite();
    return advance;
  }

private:
  const lgfx::IFont &source_;
  int nominal_;
};
}
