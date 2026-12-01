#pragma once
// Touch keyboard (ASCII letters, digits, two symbol pages) shared by the on-screen tools:
// a caption, the text field and 4 key rows; the last row holds 123/ABC, space, cancel and
// the confirm key. The Wi-Fi setup screen has its own copy with a password eye.
namespace touchKeyboard {
enum Result : uint8_t { TYPING, DONE, CANCELLED };
static char value[64] = "";
static size_t limit = 63;
static String caption, confirmKey;
static uint8_t layer = 0;
static bool allowEmpty = false;

enum : char { BACKSPACE = 1, SHIFT = 2, LAYER = 3, SPACE = 4, CANCEL = 6, OK = 7 };
static const char *const layers[4][3] = {
    {"qwertyuiop", "asdfghjkl\x01", "\x02zxcvbnm.-"},
    {"QWERTYUIOP", "ASDFGHJKL\x01", "\x02ZXCVBNM_@"},
    {"1234567890", "!@#$%^&*(\x01", "\x02)-_=+?/:;"},
    {"[]{}<>~`|\\", ",.'\"!@#$%\x01", "\x02;:?/_-+=*"}};
static const char bottomKeys[] = {LAYER, SPACE, SPACE, SPACE, SPACE, CANCEL, CANCEL, OK, OK, OK};
constexpr int FIELD_BOTTOM = 56;

inline void open(const String &title, const char *initial, size_t maxLength, const char *confirm, bool empty = false) {
  caption = title;
  strlcpy(value, initial ? initial : "", sizeof(value));
  limit = min(maxLength, sizeof(value) - 1);
  confirmKey = confirm;
  allowEmpty = empty;
  layer = 0;
}
inline int keyHeight(bool vertical) { return ((vertical ? 296 : 222) - FIELD_BOTTOM) / 4; }
inline char keyAt(int x, int y, bool vertical) {
  if (y < FIELD_BOTTOM) return 0;
  const int width = vertical ? 240 : 320;
  const int row = min(3, (y - FIELD_BOTTOM) / keyHeight(vertical)), column = min(9, x * 10 / width);
  return row < 3 ? layers[layer][row][column] : bottomKeys[column];
}
inline Result touch(int x, int y, bool vertical) {
  const char key = keyAt(x, y, vertical);
  const size_t n = strlen(value);
  switch (key) {
    case 0: return TYPING;
    case BACKSPACE: if (n) value[n - 1] = 0; return TYPING;
    case SHIFT: layer = layer == 0 ? 1 : layer == 1 ? 0 : layer == 2 ? 3 : 2; return TYPING;
    case LAYER: layer = layer < 2 ? 2 : 0; return TYPING;
    case SPACE: if (n && n < limit) { value[n] = ' '; value[n + 1] = 0; } return TYPING;
    case CANCEL: return CANCELLED;
    case OK: return n || allowEmpty ? DONE : TYPING;
    default:
      if (key >= 32 && n < limit) { value[n] = key; value[n + 1] = 0; }
      if (layer == 1) layer = 0;
      return TYPING;
  }
}
// Text in efontCN (ASCII + CJK), cut to fit; keepEnd shows the end of long input.
inline void raw(lgfx::LGFX_Sprite &b, const char *text, int x, int y, int w, int size, uint32_t ink, uint32_t bg,
                bool center = false, bool keepEnd = false) {
  // 16 px is drawn with the 14 px efont, centred in the same box: efontCN_16 alone costs
  // about 318 KB of flash, which the firmware does not have.
  if (size >= 16 && size < 24) { y += (size - 14) / 2; size = 14; }
  b.setFont(size >= 24 ? &fonts::efontCN_24 : size >= 14 ? &fonts::efontCN_14 : &fonts::efontCN_12);
  b.setTextSize(1);
  String shown = text;
  if (keepEnd) while (shown.length() > 1 && b.textWidth(shown) > w) shown = shown.substring(1);
  else if (b.textWidth(shown) > w) {
    while (shown.length() > 1 && b.textWidth(shown + "…") > w) {
      int cut = shown.length() - 1;
      while (cut > 0 && (uint8_t(shown[cut]) & 0xc0) == 0x80) --cut;
      shown = shown.substring(0, cut);
    }
    shown += "…";
  }
  lcdText::paint(b, shown, x, y, w, ink, bg, center);
}
inline void draw(lgfx::LGFX_Sprite &b, bool vertical) {
  const int w = vertical ? 240 : 320, h = vertical ? 296 : 222;
  const uint32_t bg = screenOutput::background(), panel = screenOutput::surface(0x162235);
  const uint32_t ink = screenOutput::ink(), muted = screenOutput::ink(0x8fa3bb);
  const int keyH = keyHeight(vertical);
  for (int offset = 0; offset < h; offset += ROW_HEIGHT) {
    tracker::rowStart(b);
    if (offset < FIELD_BOTTOM) {
      lcdText::draw(b, caption, 8, 2 - offset, w - 16, 12, muted, bg);
      b.fillRoundRect(4, 20 - offset, w - 8, 32, 6, panel);
      raw(b, (String(value) + "_").c_str(), 12, 27 - offset, w - 24, 16, ink, panel, false, true);
    }
    for (int row = 0; row < 4; ++row) {
      const int y = FIELD_BOTTOM + row * keyH;
      if (y - offset >= ROW_HEIGHT || y + keyH - offset <= 0) continue;
      for (int c = 0; c < 10; ++c) {
        const char key = row < 3 ? layers[layer][row][c] : bottomKeys[c];
        if (row == 3 && c > 0 && bottomKeys[c - 1] == key) continue;
        int span = 1;
        if (row == 3) while (c + span < 10 && bottomKeys[c + span] == key) ++span;
        const bool special = key < 32;
        const bool okOff = key == OK && !value[0] && !allowEmpty;
        const uint32_t fill = key == OK ? (okOff ? screenOutput::surface(0x2b3a50) : screenOutput::ink(0x34d399))
                            : special ? screenOutput::surface(0x26364b) : panel;
        const uint32_t color = key == OK ? (okOff ? muted : 0x0b1220) : ink;
        const int x = c * w / 10 + 2, kw = (c + span) * w / 10 - c * w / 10 - 4;
        b.fillRoundRect(x, y + 2 - offset, kw, keyH - 4, 6, fill);
        const int cx = x + kw / 2, cy = y + keyH / 2 - offset;
        if (key == BACKSPACE) {
          b.drawLine(cx - 8, cy, cx - 3, cy - 5, color); b.drawLine(cx - 8, cy, cx - 3, cy + 5, color);
          b.drawFastHLine(cx - 3, cy - 5, 11, color); b.drawFastHLine(cx - 3, cy + 5, 11, color);
          b.drawFastVLine(cx + 8, cy - 5, 11, color);
          b.drawLine(cx - 1, cy - 2, cx + 4, cy + 2, color); b.drawLine(cx - 1, cy + 2, cx + 4, cy - 2, color);
        } else if (key == SHIFT && layer < 2) {
          if (layer == 1) b.fillTriangle(cx, cy - 8, cx - 7, cy, cx + 7, cy, color);
          else b.drawTriangle(cx, cy - 8, cx - 7, cy, cx + 7, cy, color);
          if (layer == 1) b.fillRect(cx - 3, cy, 7, 6, color);
          else b.drawRect(cx - 3, cy, 7, 6, color);
        } else if (key == SHIFT || key == LAYER) {
          raw(b, key == SHIFT ? (layer == 2 ? "#+=" : "123") : (layer >= 2 ? "ABC" : "123"), x, y + (keyH - 12) / 2 - offset, kw, 12,
              color, fill, true);
        } else if (key == SPACE) {
          b.drawFastHLine(cx - 16, cy + 4, 33, color);
        } else if (special) {
          lcdText::draw(b, key == CANCEL ? String(text("button.cancel")) : confirmKey, x + 1, y + (keyH - 14) / 2 - offset, kw - 2,
                        14, color, fill, true);
        } else {
          const char single[2] = {key, 0};
          raw(b, single, x, y + (keyH - 16) / 2 - offset, kw, 16, color, fill, true);
        }
      }
    }
    screenOutput::present(b, offset);
  }
}
}  // namespace touchKeyboard
