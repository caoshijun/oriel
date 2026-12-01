#pragma once
// Calculator page (menu tool, not part of left/right paging). Display: a "menu" key, the
// expression line and the result; keypad 5 x 4 in landscape, 4 x 5 in portrait.
#include "calculator.h"

namespace calculatorScreen {
static calculator::Calculator engine;
constexpr uint32_t OPERATOR = 0xfcd34d, EQUALS = 0xf59e0b;
// Keys in reading order; '<' is backspace, 'n' changes the sign.
static const char landscapeKeys[] = "789/C456*<123-%n0.+=";
static const char portraitKeys[] = "C<%/789*456-123+n0.=";
inline const char *keys(bool vertical) { return vertical ? portraitKeys : landscapeKeys; }
inline int columns(bool vertical) { return vertical ? 4 : 5; }
inline int keypadTop(bool vertical) { return vertical ? 80 : 64; }
inline int keypadHeight(bool vertical) { return vertical ? 216 : 158; }
inline bool isOperator(char k) { return k == '+' || k == '-' || k == '*' || k == '/'; }
inline bool isFunction(char k) { return k == 'C' || k == '<' || k == '%' || k == 'n'; }

// 'M' for the menu key, a key character, or 0.
inline char hit(int x, int y, bool vertical) {
  const int width = vertical ? 240 : 320;
  if (y < 0 || x < 0 || x >= width) return 0;
  if (y < (vertical ? 34 : 32) && x < (vertical ? 72 : 70)) return 'M';
  const int top = keypadTop(vertical), height = keypadHeight(vertical);
  if (y < top || y >= top + height) return 0;
  const int cols = columns(vertical), rows = 20 / cols;
  return keys(vertical)[((y - top) * rows / height) * cols + x * cols / width];
}
inline void press(char key) { engine.press(key); }

inline void label(lgfx::LGFX_Sprite &b, char key, int x, int y, int w, int h, uint32_t ink, uint32_t bg) {
  if (key == '<') {  // backspace: a key-cap outline with a cross
    const int cx = x + w / 2, cy = y + h / 2;
    b.drawLine(cx - 13, cy, cx - 6, cy - 8, ink);
    b.drawLine(cx - 13, cy, cx - 6, cy + 8, ink);
    b.drawFastHLine(cx - 6, cy - 8, 20, ink);
    b.drawFastHLine(cx - 6, cy + 8, 20, ink);
    b.drawFastVLine(cx + 14, cy - 8, 17, ink);
    b.drawLine(cx - 1, cy - 4, cx + 7, cy + 4, ink);
    b.drawLine(cx - 1, cy + 4, cx + 7, cy - 4, ink);
    return;
  }
  const char *text = key == '/' ? "\xc3\xb7" : key == '*' ? "\xc3\x97" : key == '-' ? "\xef\xbc\x8d"
                   : key == 'n' ? "\xc2\xb1" : nullptr;
  char single[2] = {key, 0};
  b.setFont(&fonts::efontCN_24);
  b.setTextSize(1);
  lcdText::paint(b, text ? text : single, x, y + (h - 24) / 2, w, ink, bg, true);
}

inline void drawPage(lgfx::LGFX_Sprite &b, bool vertical) {
  const int width = vertical ? 240 : 320, height = vertical ? 296 : 222;
  const uint32_t bg = screenOutput::background();
  char result[40];
  engine.display(result, sizeof(result));
  const bool error = engine.error();
  const String shown = error ? String(text("calc.error")) : String(result);
  // Expression: keep the end visible.
  String expression = engine.expression();
  b.setFont(&fonts::efontCN_14);
  const int expressionW = width - (vertical ? 84 : 82);
  while (expression.length() && b.textWidth(expression) > expressionW) {
    int cut = 1;
    while (cut < int(expression.length()) && (uint8_t(expression[cut]) & 0xc0) == 0x80) ++cut;
    expression = expression.substring(cut);
  }
  const int cols = columns(vertical), rows = 20 / cols, top = keypadTop(vertical), keysH = keypadHeight(vertical);
  const bool plain = !error && !strchr(result, 'e');
  const int resultTop = vertical ? 34 : 30, resultH = vertical ? 40 : 30;
  const int resultRight = width - 8, resultW = width - 16;
  int numberW = 0;
  const auto *font = plain ? numbers::fit(displaySettings.weatherRegular, resultW, numbers::valueHeight(resultH, displaySettings.weatherRegular),
                                          [&](const numbers::Strike &s) { return numbers::textWidth(s, result); })
                           : nullptr;
  if (font) numberW = numbers::textWidth(*font, result);
  for (int offset = 0; offset < height; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    if (offset < keypadTop(vertical)) {
      b.fillRoundRect(4, 4 - offset, vertical ? 64 : 62, 26, 8, screenOutput::surface(0x1d2b40));
      lcdText::draw(b, text("footer.menu"), 6, 10 - offset, vertical ? 60 : 58, 12, screenOutput::ink(), screenOutput::surface(0x1d2b40), true);
      b.setFont(&fonts::efontCN_14);
      const int ew = b.textWidth(expression);
      lcdText::paint(b, expression, width - 8 - ew, (vertical ? 10 : 9) - offset, ew + 1, screenOutput::ink(0x8fa3bb), bg);
      if (font) {
        numbers::value(b, result, resultRight - numberW, resultTop - offset, numberW + 1, resultH, displaySettings.weatherRegular,
                       screenOutput::ink(), bg);
      } else {
        const int w = lcdText::width(b, shown, 24);
        lcdText::draw(b, shown, max(8, resultRight - w), resultTop + (resultH - 24) / 2 - offset, min(w + 1, resultW), 24,
                      error ? screenOutput::warning() : screenOutput::ink(), bg);
      }
    }
    for (int i = 0; i < 20; ++i) {
      const int r = i / cols, c = i % cols;
      const int x = c * width / cols, y = top + r * keysH / rows;
      const int w = (c + 1) * width / cols - x, h = top + (r + 1) * keysH / rows - y;
      if (y - offset >= ROW_HEIGHT || y + h - offset <= 0) continue;
      const char key = keys(vertical)[i];
      const uint32_t fill = key == '=' ? screenOutput::ink(EQUALS) : isOperator(key) ? screenOutput::surface(0x3a3218)
                          : isFunction(key) ? screenOutput::surface(0x26364b) : screenOutput::surface(0x162235);
      const uint32_t ink = key == '=' ? 0x0b1220 : isOperator(key) ? screenOutput::ink(OPERATOR)
                         : key == 'C' ? screenOutput::ink(0xf87171) : screenOutput::ink();
      b.fillRoundRect(x + 3, y + 3 - offset, w - 6, h - 6, 8, fill);
      label(b, key, x + 3, y + 3 - offset, w - 6, h - 6, ink, fill);
    }
    screenOutput::present(b, offset);
  }
}
}  // namespace calculatorScreen
