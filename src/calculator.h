#pragma once
// Four-function calculator with operator precedence (x / before + -), percent, sign change,
// backspace and repeated "=" (repeats the last operation). 12 significant digits; overflow and
// division by zero show an error until the next key. Pure (host-testable).
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

namespace calculator {
constexpr int DIGITS = 12, TOKENS = 31;
enum Key : char {
  K0 = '0', K1, K2, K3, K4, K5, K6, K7, K8, K9,
  POINT = '.', ADD = '+', SUBTRACT = '-', MULTIPLY = '*', DIVIDE = '/',
  EQUALS = '=', CLEAR = 'C', BACK = '<', PERCENT = '%', NEGATE = 'n'
};

// Shortest text with at most 12 significant digits ("0.1", "-3", "1.5e+15").
inline void format(double v, char *out, size_t size) {
  if (v == 0) { snprintf(out, size, "0"); return; }
  const double a = fabs(v);
  char buffer[32];
  if (a >= 1e12 || a < 1e-9) {
    snprintf(buffer, sizeof(buffer), "%.*e", DIGITS - 1, v);
    // Trim trailing zeros of the mantissa: 1.500000000000e+15 -> 1.5e+15
    char *e = strchr(buffer, 'e');
    char exponent[12] = "";
    if (e) { strncpy(exponent, e, sizeof(exponent) - 1); *e = 0; }
    char *end = buffer + strlen(buffer) - 1;
    if (strchr(buffer, '.')) {
      while (end > buffer && *end == '0') *end-- = 0;
      if (*end == '.') *end = 0;
    }
    snprintf(out, size, "%s%s", buffer, exponent);
    return;
  }
  snprintf(buffer, sizeof(buffer), "%.*g", DIGITS, v);
  if (strchr(buffer, 'e')) {  // %g chose an exponent for a value we print plainly
    const int whole = a >= 1 ? int(floor(log10(a))) + 1 : 0;
    snprintf(buffer, sizeof(buffer), "%.*f", DIGITS - whole > 0 ? DIGITS - whole : 0, v);
    if (strchr(buffer, '.')) {
      char *end = buffer + strlen(buffer) - 1;
      while (*end == '0') *end-- = 0;
      if (*end == '.') *end = 0;
    }
  }
  snprintf(out, size, "%s", strcmp(buffer, "-0") ? buffer : "0");
}
inline double round12(double v) {
  if (v == 0 || !isfinite(v)) return v;
  char buffer[40];
  snprintf(buffer, sizeof(buffer), "%.*e", DIGITS - 1, v);
  return atof(buffer);
}

class Calculator {
 public:
  Calculator() { clear(); }
  void clear() {
    count_ = 0;
    entry_[0] = 0;
    value_ = 0;
    error_ = false;
    evaluated_ = false;
    lastOp_ = 0;
    lastOperand_ = 0;
    expression_[0] = 0;
  }
  bool error() const { return error_; }
  // Display line: the number being typed, or the latest result.
  void display(char *out, size_t size) const {
    if (error_) { snprintf(out, size, "E"); return; }
    if (entry_[0]) { snprintf(out, size, "%s", entry_); return; }
    format(value_, out, size);
  }
  // Expression line, e.g. "12 + 3 ×" or "12 + 3 × 4 =" (UTF-8 operators).
  const char *expression() const { return expression_; }

  void press(char key) {
    if (key == CLEAR) { clear(); return; }
    if (error_) {
      if ((key >= '0' && key <= '9') || key == POINT) clear();
      else return;
    }
    if ((key >= '0' && key <= '9') || key == POINT) { type(key); return; }
    switch (key) {
      case BACK: back(); break;
      case NEGATE: negate(); break;
      case PERCENT: percent(); break;
      case ADD: case SUBTRACT: case MULTIPLY: case DIVIDE: op(key); break;
      case EQUALS: equals(); break;
      default: break;
    }
  }

 private:
  struct Token { bool op; char symbol; double value; };
  Token tokens_[TOKENS];
  int count_;
  char entry_[24];
  double value_;
  bool error_, evaluated_;
  char lastOp_;
  double lastOperand_;
  char expression_[96];

  static int significant(const char *s) {
    int n = 0;
    bool leading = true;
    for (; *s; ++s) {
      if (*s < '0' || *s > '9') continue;
      if (leading && *s == '0') continue;
      leading = false;
      ++n;
    }
    return n;
  }
  void type(char key) {
    if (evaluated_) { count_ = 0; evaluated_ = false; lastOp_ = 0; }
    char *e = entry_;
    const bool negative = e[0] == '-';
    if (key == POINT) {
      if (strchr(e, '.')) return;
      if (!e[0] || !strcmp(e, "-")) strcat(e, "0");
      strcat(e, ".");
    } else {
      if (significant(e) >= DIGITS) return;
      if (!strcmp(e + negative, "0")) e[negative] = 0;  // replace a lone leading zero
      const size_t n = strlen(e);
      e[n] = key;
      e[n + 1] = 0;
    }
    rebuild();
  }
  void back() {
    if (evaluated_) return;
    const size_t n = strlen(entry_);
    if (!n) return;
    entry_[n - 1] = 0;
    if (!strcmp(entry_, "-")) entry_[0] = 0;
    rebuild();
  }
  void setEntry(double v) {
    format(v, entry_, sizeof(entry_));
    if (strchr(entry_, 'e')) {  // keep exponents out of the editable entry
      value_ = v;
      entry_[0] = 0;
    }
  }
  void negate() {
    if (entry_[0]) {
      if (entry_[0] == '-') memmove(entry_, entry_ + 1, strlen(entry_));
      else if (strcmp(entry_, "0") && strcmp(entry_, "0.")) {
        memmove(entry_ + 1, entry_, strlen(entry_) + 1);
        entry_[0] = '-';
      }
    } else {
      if (evaluated_) { count_ = 0; evaluated_ = false; lastOp_ = 0; }
      value_ = -value_;
      setEntry(value_);
    }
    rebuild();
  }
  void percent() {
    double v = entry_[0] ? atof(entry_) : value_;
    if (evaluated_) { count_ = 0; evaluated_ = false; lastOp_ = 0; }
    // "a + b %" means b percent of a (as on most calculators); otherwise b / 100.
    if (count_ >= 2 && tokens_[count_ - 1].op && (tokens_[count_ - 1].symbol == ADD || tokens_[count_ - 1].symbol == SUBTRACT)) {
      double base;
      if (!evaluate(count_ - 1, base)) return;
      v = base * v / 100;
    } else {
      v /= 100;
    }
    v = round12(v);
    value_ = v;
    setEntry(v);
    rebuild();
  }
  void push(double v) {
    if (count_ >= TOKENS - 1) {  // fold a long chain into its value
      double folded;
      if (!evaluate(count_, folded)) return;
      count_ = 0;
      tokens_[count_++] = {false, 0, folded};
    }
    tokens_[count_++] = {false, 0, v};
  }
  void op(char symbol) {
    if (evaluated_) {
      count_ = 0;
      evaluated_ = false;
      lastOp_ = 0;
      tokens_[count_++] = {false, 0, value_};
    } else if (entry_[0]) {
      push(atof(entry_));
      entry_[0] = 0;
    } else if (count_ && tokens_[count_ - 1].op) {
      tokens_[count_ - 1].symbol = symbol;  // change the pending operator
      rebuild();
      return;
    } else {
      push(value_);
    }
    tokens_[count_++] = {true, symbol, 0};
    // Show the running value: the whole chain for + -, the current product for x /.
    double v;
    if (symbol == ADD || symbol == SUBTRACT) {
      if (!evaluate(count_ - 1, v)) return;
    } else {
      int start = count_ - 2;
      while (start >= 2 && tokens_[start - 1].op &&
             (tokens_[start - 1].symbol == MULTIPLY || tokens_[start - 1].symbol == DIVIDE)) start -= 2;
      if (!evaluateRange(start, count_ - 1, v)) return;
    }
    value_ = v;
    rebuild();
  }
  void equals() {
    if (evaluated_) {
      if (!lastOp_) return;
      double v;
      if (!apply(value_, lastOp_, lastOperand_, v)) return;
      char a[32], b[32];
      format(value_, a, sizeof(a));
      format(lastOperand_, b, sizeof(b));
      value_ = v;
      snprintf(expression_, sizeof(expression_), "%s %s %s =", a, symbolText(lastOp_), b);
      return;
    }
    if (entry_[0]) { push(atof(entry_)); entry_[0] = 0; }
    else if (count_ && tokens_[count_ - 1].op) --count_;  // "2 + =" uses 2
    else if (!count_) push(value_);
    if (count_ >= 3) { lastOp_ = tokens_[count_ - 2].symbol; lastOperand_ = tokens_[count_ - 1].value; }
    else lastOp_ = 0;
    rebuild();
    double v;
    if (!evaluate(count_, v)) return;
    const size_t n = strlen(expression_);
    snprintf(expression_ + n, sizeof(expression_) - n, " =");
    value_ = v;
    evaluated_ = true;
  }
  static const char *symbolText(char s) {
    return s == ADD ? "+" : s == SUBTRACT ? "-" : s == MULTIPLY ? "\xc3\x97" : "\xc3\xb7";
  }
  bool fail() {
    error_ = true;
    entry_[0] = 0;
    count_ = 0;
    evaluated_ = false;
    lastOp_ = 0;
    return false;
  }
  bool apply(double a, char symbol, double b, double &out) {
    if (symbol == DIVIDE && b == 0) return fail();
    out = symbol == ADD ? a + b : symbol == SUBTRACT ? a - b : symbol == MULTIPLY ? a * b : a / b;
    out = round12(out);
    if (!isfinite(out) || fabs(out) >= 1e100) return fail();
    if (fabs(out) < 1e-99) out = 0;
    return true;
  }
  // Tokens [start, end): number (op number)*, with x / before + -.
  bool evaluateRange(int start, int end, double &out) {
    double sum = 0, term = 0;
    char sumOp = ADD;
    bool haveTerm = false;
    char termOp = 0;
    for (int i = start; i < end; ++i) {
      const Token &t = tokens_[i];
      if (!t.op) {
        if (!haveTerm) { term = t.value; haveTerm = true; }
        else if (!apply(term, termOp, t.value, term)) return false;
        continue;
      }
      if (t.symbol == MULTIPLY || t.symbol == DIVIDE) { termOp = t.symbol; continue; }
      if (!apply(sum, sumOp, term, sum)) return false;
      sumOp = t.symbol;
      haveTerm = false;
    }
    if (haveTerm && !apply(sum, sumOp, term, sum)) return false;
    out = sum;
    return true;
  }
  bool evaluate(int end, double &out) { return evaluateRange(0, end, out); }
  void rebuild() {
    expression_[0] = 0;
    for (int i = 0; i < count_; ++i) {
      char part[32];
      if (tokens_[i].op) snprintf(part, sizeof(part), "%s", symbolText(tokens_[i].symbol));
      else format(tokens_[i].value, part, sizeof(part));
      const size_t n = strlen(expression_);
      snprintf(expression_ + n, sizeof(expression_) - n, "%s%s", n ? " " : "", part);
    }
  }
};
}  // namespace calculator
