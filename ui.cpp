#include "ui.h"
#include "display_st7305.h"
#include "money_utils.h"
#include "balance_guard.h"
#include "lunar.h"

#include <algorithm>
#include <esp_heap_caps.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

St7305* g_flush_panel = nullptr;

// Generated from Microsoft YaHei for exactly the UI character set (ASCII + all strings in ui.cpp).
extern "C" const lv_font_t uiFont12;
extern "C" const lv_font_t uiFont14;
extern "C" const lv_font_t uiFont16;
extern "C" const lv_font_t uiFont36;
const lv_font_t* bodyFont() { return &uiFont14; }
const lv_font_t* smallFont() { return &uiFont12; }
const lv_font_t* titleFont() { return &uiFont16; }

namespace {
void currencyLabel(const char* currency, uint8_t language, char* out, size_t cap) {
  if(!currency || !*currency) { if(cap) out[0] = '\0'; return; }
  if(language == 1) { snprintf(out, cap, "%s", currency); return; }
  if(strcasecmp(currency, "CNY") == 0 || strcasecmp(currency, "RMB") == 0) snprintf(out, cap, "人民币");
  else if(strcasecmp(currency, "USD") == 0) snprintf(out, cap, "美元");
  else if(strcasecmp(currency, "EUR") == 0) snprintf(out, cap, "欧元");
  else if(strcasecmp(currency, "GBP") == 0) snprintf(out, cap, "英镑");
  else if(strcasecmp(currency, "JPY") == 0) snprintf(out, cap, "日元");
  else if(strcasecmp(currency, "HKD") == 0) snprintf(out, cap, "港币");
  else snprintf(out, cap, "%s", currency);
}

void formatHHMMAtTz(uint32_t epoch, int16_t tzMinutes, char* out, size_t cap) {
  if(epoch == 0) { snprintf(out, cap, "--:--"); return; }
  const time_t local = static_cast<time_t>(epoch) + static_cast<int32_t>(tzMinutes) * 60;
  struct tm tm{}; gmtime_r(&local, &tm); strftime(out, cap, "%H:%M", &tm);
}

void formatUtcOffset(int16_t tzMinutes, char* out, size_t cap) {
  const int a = tzMinutes < 0 ? -static_cast<int>(tzMinutes) : static_cast<int>(tzMinutes);
  snprintf(out, cap, "UTC%s%02d:%02d", tzMinutes < 0 ? "-" : "+", a / 60, a % 60);
}
} // namespace

// Alias glyph pool: these characters are intentionally embedded so Chinese account labels are usable.
static const char kAliasGlyphPool[] = "我的你的他她它我们你们他们自己家里家人家庭公司同事团队工作测试备用备份新旧临时共享公共主副个人员工老板客户朋友项目小组常用普通高级免费付费王李张刘陈杨黄赵吴周徐孙马朱胡郭何高林罗郑梁谢宋唐许韩冯邓曹彭曾肖田董袁潘于蒋蔡余杜叶程苏魏吕丁任沈姚卢姜崔钟谭陆汪范金石廖贾夏韦付方白邹孟熊秦邱江尹薛闫段雷侯龙史陶黎贺顾毛郝龚邵万钱严覃武戴莫孔向汤";

// Seven-segment glyphs drawn from ordinary LVGL rectangles. This keeps every edge crisp
// on the 1-bit panel and avoids loading a large antialiased font just for figures.
class SegRun {
 public:
  SegRun(lv_obj_t* parent, const char* pattern, int x, int y, int digitW, int digitH, int thick, int gap, int colonW)
      : parent_(parent), x_(x), y_(y), digitW_(digitW), digitH_(digitH), thick_(thick), gap_(gap), colonW_(colonW) {
    memset(cells_, 0, sizeof(cells_));
    lv_obj_t* root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    int cx = 0;
    for(const char* p = pattern; *p && count_ < kMaxCells; ++p) {
      Cell& c = cells_[count_++];
      c = Cell{};
      if(*p == ':') {
        c.width = colonW_;
        c.root = lv_obj_create(root);
        lv_obj_remove_style_all(c.root);
        lv_obj_clear_flag(c.root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(c.root, cx, 0);
        lv_obj_set_size(c.root, c.width, digitH_);
        lv_obj_set_style_bg_opa(c.root, LV_OPA_TRANSP, 0);
        c.dot[0] = makeDot(c.root, (c.width - thick_) / 2, digitH_ / 4);
        c.dot[1] = makeDot(c.root, (c.width - thick_) / 2, (digitH_ * 3) / 4);
      } else if(*p == '.') {
        c.width = std::max(thick_ + 2, colonW_);
        c.root = lv_obj_create(root);
        lv_obj_remove_style_all(c.root);
        lv_obj_clear_flag(c.root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(c.root, cx, 0);
        lv_obj_set_size(c.root, c.width, digitH_);
        lv_obj_set_style_bg_opa(c.root, LV_OPA_TRANSP, 0);
        c.dot[0] = makeDot(c.root, 0, digitH_ - thick_);
      } else {
        c.width = digitW_;
        c.root = lv_obj_create(root);
        lv_obj_remove_style_all(c.root);
        lv_obj_clear_flag(c.root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(c.root, cx, 0);
        lv_obj_set_size(c.root, digitW_, digitH_);
        lv_obj_set_style_bg_opa(c.root, LV_OPA_TRANSP, 0);
        makeSegments(c);
      }
      cx += c.width + gap_;
    }
    totalWidth_ = cx - gap_;
    lv_obj_set_pos(root, x_, y_);
    lv_obj_set_size(root, std::max(totalWidth_, 1), digitH_);
    root_ = root;
  }

  void set(const char* text) {
    const int n = static_cast<int>(strlen(text));
    for(int i = 0; i < count_; ++i) {
      Cell& c = cells_[i];
      if(c.dot[0] || c.dot[1]) continue;
      const char ch = (i < n) ? text[i] : ' ';
      const uint8_t mask = segmentsFor(ch);
      for(int s = 0; s < 7; ++s) {
        if(!c.seg[s]) continue;
        if(mask & (1u << s)) lv_obj_clear_flag(c.seg[s], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(c.seg[s], LV_OBJ_FLAG_HIDDEN);
      }
    }
  }

  void setVisible(bool visible) {
    if(!root_) return;
    if(visible) lv_obj_clear_flag(root_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
  }

 private:
  static constexpr int kMaxCells = 16;
  struct Cell {
    lv_obj_t* root = nullptr;
    lv_obj_t* seg[7]{};
    lv_obj_t* dot[2]{};
    int width = 0;
  };

  static uint8_t segmentsFor(char ch) {
    // Bit order: A top, B upper-right, C lower-right, D bottom, E lower-left, F upper-left, G middle.
    static const uint8_t digits[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    if(ch >= '0' && ch <= '9') return digits[ch - '0'];
    if(ch == '-') return 0x40;
    if(ch == ' ') return 0x00;
    return 0x00;
  }

  lv_obj_t* makeDot(lv_obj_t* parent, int x, int y) {
    lv_obj_t* d = lv_obj_create(parent);
    lv_obj_remove_style_all(d);
    lv_obj_clear_flag(d, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(d, x, y);
    lv_obj_set_size(d, thick_, thick_);
    lv_obj_set_style_bg_color(d, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(d, 0, 0);
    return d;
  }

  lv_obj_t* makeBlock(Cell& c, int x, int y, int w, int h) {
    lv_obj_t* s = lv_obj_create(c.root);
    lv_obj_remove_style_all(s);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(s, x, y);
    lv_obj_set_size(s, w, h);
    lv_obj_set_style_bg_color(s, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s, 0, 0);
    return s;
  }

  void makeSegments(Cell& c) {
    // The gap between segments is deliberately smaller than the inter-digit gap;
    // sharing one value made the glyphs look broken even though their logic was correct.
    constexpr int sg = 2; // internal segment gap in pixels
    const int side = (digitH_ - 3 * thick_ - 4 * sg) / 2;
    if(side <= 0) return;
    const int hx = thick_ + sg;
    const int hw = digitW_ - 2 * (thick_ + sg);
    const int yUpper = thick_ + sg;
    const int yMid = yUpper + side + sg;
    const int yLower = yMid + thick_ + sg;
    const int yBottom = yLower + side + sg;
    // Index order must match the bit order documented in segmentsFor().
    c.seg[0] = makeBlock(c, hx, 0, hw, thick_);
    c.seg[1] = makeBlock(c, digitW_ - thick_, yUpper, thick_, side);
    c.seg[2] = makeBlock(c, digitW_ - thick_, yLower, thick_, side);
    c.seg[3] = makeBlock(c, hx, yBottom, hw, thick_);
    c.seg[4] = makeBlock(c, 0, yLower, thick_, side);
    c.seg[5] = makeBlock(c, 0, yUpper, thick_, side);
    c.seg[6] = makeBlock(c, hx, yMid, hw, thick_);
  }

  lv_obj_t* parent_ = nullptr;
  lv_obj_t* root_ = nullptr;
  int x_ = 0, y_ = 0, digitW_ = 0, digitH_ = 0, thick_ = 0, gap_ = 0, colonW_ = 0;
  Cell cells_[kMaxCells]{};
  int count_ = 0;
  int totalWidth_ = 0;
};

// A compact dynamic seven-segment renderer that paints the whole figure from one
// LVGL object during DRAW_MAIN. Text is trimmed (no leading/trailing blank cells),
// laid out from its actual characters, and optionally right-aligned in maxWidth.
// The main-card large style is bold (16x40, 4 px strokes, 1 px segment gaps, 3 px character gaps).
// Large main-card figures therefore cost one widget instead of ~85 rectangles.
class SegView {
 public:
  SegView(lv_obj_t* parent, int maxWidth, bool rightAligned, int digitW, int digitH, int thick, int gap, int punctW, int x, int y)
      : maxWidth_(maxWidth), rightAligned_(rightAligned), x_(x), y_(y), digitH_(digitH),
        baseDigitW_(digitW), baseThick_(thick), baseGap_(gap), basePunctW_(punctW) {
    text_[0] = '\0'; digitW_ = baseDigitW_; thick_ = baseThick_; gap_ = baseGap_; punctW_ = basePunctW_; totalWidth_ = 1;
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(root_, x_, y_);
    lv_obj_set_size(root_, 1, digitH_);
    lv_obj_set_style_bg_opa(root_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(root_, 0, 0);
    lv_obj_add_event_cb(root_, drawEvent, LV_EVENT_DRAW_MAIN, this);
  }
  void set(const char* text) {
    if(!root_) return;
    const char* in = text ? text : "";
    while(*in == ' ') ++in;
    char norm[20]; size_t n = strlen(in); if(n > sizeof(norm) - 1) n = sizeof(norm) - 1;
    memcpy(norm, in, n); norm[n] = '\0';
    while(n > 0 && norm[n - 1] == ' ') norm[--n] = '\0';
    if(strcmp(text_, norm) == 0) return;
    lv_obj_invalidate(root_);
    strcpy(text_, norm);
    layout();
    lv_obj_set_x(root_, x_ + (rightAligned_ ? maxWidth_ - totalWidth_ : 0));
    lv_obj_set_width(root_, totalWidth_ > 0 ? totalWidth_ : 1);
    lv_obj_invalidate(root_);
  }
  void setVisible(bool visible) {
    if(!root_) return;
    if(visible) lv_obj_clear_flag(root_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
  }
 private:
  static constexpr int kMaxCells = 20;
  struct Cell { uint8_t type = 0; int x = 0, width = 0; }; // 0 digit, 1 colon, 2 dot
  static int widthFor(const char* s, int dw, int gap, int pw) {
    int w = 0, n = 0; for(const char* p = s; *p; ++p) { w += (*p == '.' || *p == ':') ? pw : dw; ++n; }
    return w + (n > 0 ? (n - 1) * gap : 0);
  }
  void layout() {
    const int n = static_cast<int>(strlen(text_));
    digitW_ = baseDigitW_; thick_ = baseThick_; gap_ = baseGap_; punctW_ = basePunctW_;
    if(maxWidth_ > 0 && widthFor(text_, digitW_, gap_, punctW_) > maxWidth_) {
      // Longer balances: still 7-seg, stepped down in width/stroke/spacing while staying legible.
      digitW_ = 20; thick_ = 4; gap_ = 2; punctW_ = 5;
      if(widthFor(text_, digitW_, gap_, punctW_) > maxWidth_) {
        digitW_ = 16; thick_ = 3; gap_ = 2; punctW_ = 4;
        if(widthFor(text_, digitW_, gap_, punctW_) > maxWidth_) { digitW_ = 12; thick_ = 2; gap_ = 1; punctW_ = 3; }
      }
    }
    int cx = 0; count_ = 0;
    for(int i = 0; i < n && count_ < kMaxCells; ++i) {
      Cell& c = cells_[count_++]; c = Cell{};
      c.type = text_[i] == ':' ? 1 : (text_[i] == '.' ? 2 : 0);
      c.width = c.type == 0 ? digitW_ : punctW_; c.x = cx;
      cx += c.width + gap_;
    }
    totalWidth_ = count_ > 0 ? cx - gap_ : 1;
  }
  static uint8_t segmentsFor(char ch) {
    static const uint8_t digits[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    if(ch >= '0' && ch <= '9') return digits[ch - '0'];
    if(ch == '-') return 0x40;
    return 0x00;
  }
  static void putRect(lv_layer_t* layer, int x, int y, int w, int h) {
    if(w <= 0 || h <= 0) return;
    lv_draw_rect_dsc_t d; lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_black(); d.bg_opa = LV_OPA_COVER; d.border_width = 0; d.radius = 0;
    lv_area_t a; a.x1 = x; a.y1 = y; a.x2 = x + w - 1; a.y2 = y + h - 1;
    lv_draw_rect(layer, &d, &a);
  }
  void drawCell(lv_layer_t* layer, int ax, int ay, int i, char ch) const {
    const Cell& c = cells_[i];
    if(c.type == 1) {
      const int dx = ax + c.x + (c.width - thick_) / 2;
      putRect(layer, dx, ay + digitH_ / 4, thick_, thick_);
      putRect(layer, dx, ay + (digitH_ * 3) / 4, thick_, thick_);
      return;
    }
    if(c.type == 2) { putRect(layer, ax + c.x + (c.width - thick_) / 2, ay + digitH_ - thick_, thick_, thick_); return; }
    const uint8_t mask = segmentsFor(ch); if(!mask) return;
    constexpr int sg = 1; // 1 px internal segment gap: bold connected strokes for macro readability
    const int side = (digitH_ - 3 * thick_ - 4 * sg) / 2; if(side <= 0) return;
    const int hx = thick_ + sg; const int hw = digitW_ - 2 * (thick_ + sg);
    const int yUpper = thick_ + sg; const int yMid = yUpper + side + sg;
    const int yLower = yMid + thick_ + sg; const int yBottom = yLower + side + sg;
    const int ox = ax + c.x;
    if(mask & 0x01) putRect(layer, ox + hx, ay, hw, thick_);
    if(mask & 0x02) putRect(layer, ox + digitW_ - thick_, ay + yUpper, thick_, side);
    if(mask & 0x04) putRect(layer, ox + digitW_ - thick_, ay + yLower, thick_, side);
    if(mask & 0x08) putRect(layer, ox + hx, ay + yBottom, hw, thick_);
    if(mask & 0x10) putRect(layer, ox, ay + yLower, thick_, side);
    if(mask & 0x20) putRect(layer, ox, ay + yUpper, thick_, side);
    if(mask & 0x40) putRect(layer, ox + hx, ay + yMid, hw, thick_);
  }
  static void drawEvent(lv_event_t* e) {
    SegView* s = static_cast<SegView*>(lv_event_get_user_data(e));
    lv_layer_t* layer = lv_event_get_layer(e);
    lv_area_t coords; lv_obj_get_coords(s->root_, &coords);
    for(int i = 0; i < s->count_; ++i) s->drawCell(layer, coords.x1, coords.y1, i, s->text_[i]);
  }
  lv_obj_t* root_ = nullptr;
  int maxWidth_ = 0, x_ = 0, y_ = 0, digitH_ = 0;
  int baseDigitW_ = 0, baseThick_ = 0, baseGap_ = 0, basePunctW_ = 0;
  bool rightAligned_ = false;
  int digitW_ = 0, thick_ = 0, gap_ = 0, punctW_ = 0, totalWidth_ = 1;
  Cell cells_[kMaxCells]{}; int count_ = 0; char text_[20]{};
};

float easeOutBack(float t) {
  const float c1 = 1.70158f;
  const float c3 = c1 + 1.0f;
  const float u = t - 1.0f;
  return 1.0f + c3 * u * u * u + c1 * u * u;
}

bool Ui::begin(St7305* panel) {
  panel_ = panel;
  if(!panel_ || !panel_->ready()) return false;
  lv_init();
  display_ = lv_display_create(cfg::kScreenW, cfg::kScreenH);
  if(!display_) return false;
  lv_display_set_color_format(display_, LV_COLOR_FORMAT_I1);
  lv_display_set_flush_cb(display_, flushCb);
  lv_display_set_buffers(display_, drawBuf_, nullptr, sizeof(drawBuf_), LV_DISPLAY_RENDER_MODE_FULL);
  g_flush_panel = panel_;
  buildUi();
  entrancePending_ = true;
  entranceStartMs_ = millis() + 180;
  updateFocusStyle();
  lv_obj_invalidate(lv_screen_active());
  return true;
}

void Ui::flushCb(lv_display_t* disp, const lv_area_t*, uint8_t* px_map) {
  // For an indexed LVGL draw buffer, the first 8 bytes are the palette header.
  // The rendered 400 x 300 monochrome pixels follow at px_map + 8.
  if(g_flush_panel && px_map) g_flush_panel->show(px_map + 8);
  lv_display_flush_ready(disp);
}

lv_obj_t* Ui::makeLabel(lv_obj_t* parent, const char* text, const lv_font_t* font, int x, int y) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_remove_style_all(l);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_black(), 0);
  lv_obj_set_style_text_opa(l, LV_OPA_COVER, 0);
  lv_label_set_text(l, text);
  lv_obj_set_pos(l, x, y);
  return l;
}

lv_obj_t* Ui::makeRule(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* r = lv_obj_create(parent);
  lv_obj_remove_style_all(r);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(r, x, y);
  lv_obj_set_size(r, w, h);
  lv_obj_set_style_bg_color(r, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(r, 0, 0);
  return r;
}

void Ui::buildUi() {
  lv_obj_t* scr = lv_screen_active();
  lv_obj_remove_style_all(scr);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(scr, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(scr, lv_color_black(), 0);
  lv_obj_set_style_border_width(scr, 2, 0);
  lv_obj_set_style_border_opa(scr, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(scr, 0, 0);
  lv_obj_set_style_pad_all(scr, 0, 0);

  // Header: deliberately restrained, like a printed instrument fascia.
  brandLabel_ = makeLabel(scr, "AI 额度", titleFont(), 16, 10);
  wifiLabel_ = makeLabel(scr, "网络 --  电量 --%", smallFont(), 0, 11);
  lv_obj_align(wifiLabel_, LV_ALIGN_TOP_RIGHT, -16, 11);
  rules_[0] = makeRule(scr, 14, 32, 372, 2);

  // Clock: fixed-cell seven segment figures. A second changes, but digit positions never do.
  time_ = new SegRun(scr, "00:00:00", 14, 46, 30, 56, 5, 4, 8);
  time_->set("--:--:--");
  dateLabel_ = makeLabel(scr, "---- -- --", bodyFont(), 258, 39);
  weekLabel_ = makeLabel(scr, "---", titleFont(), 258, 60);
  tempLabel_ = makeLabel(scr, "温度 --.-℃", bodyFont(), 258, 82);
  humLabel_ = makeLabel(scr, "湿度 -- %", bodyFont(), 258, 99);
  rules_[1] = makeRule(scr, 14, 118, 372, 2);

  // Two provider cards. The black border thickness is the focus ring; there is no colour.
  const int cardX[2] = {14, 204};
  for(int i = 0; i < 2; ++i) {
    lv_obj_t* c = lv_obj_create(scr);
    lv_obj_remove_style_all(c);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(c, cardX[i], 138);
    lv_obj_set_size(c, 182, 118);
    lv_obj_set_style_bg_color(c, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(c, lv_color_black(), 0);
    lv_obj_set_style_border_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_radius(c, 4, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    card_[i] = c;
    balanceTitle_[i] = makeLabel(c, i == 0 ? "DEEPSEEK" : "XIXIAPI", titleFont(), 12, 8);
    lv_label_set_long_mode(balanceTitle_[i], LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(balanceTitle_[i], 112);
    balanceCurrency_[i] = makeLabel(c, "", smallFont(), 0, 11);
    lv_obj_align(balanceCurrency_[i], LV_ALIGN_TOP_RIGHT, -12, 11);
    makeRule(c, 12, 34, 158, 1);
    balanceValue_[i] = makeLabel(c, "--", titleFont(), 12, 53);
    balanceSeg_[i] = new SegView(c, 160, true, 26, 46, 6, 4, 7, 11, 40);
    balanceSeg_[i]->set("");
    balanceSeg_[i]->setVisible(false);
    balanceFooter_[i] = makeLabel(c, "未配置", smallFont(), 12, 94);
    lv_label_set_long_mode(balanceFooter_[i], LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(balanceFooter_[i], 158);
  }

  envFocusBox_ = lv_obj_create(scr);
  lv_obj_remove_style_all(envFocusBox_);
  lv_obj_clear_flag(envFocusBox_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(envFocusBox_, 250, 35); lv_obj_set_size(envFocusBox_, 134, 82);
  lv_obj_set_style_bg_opa(envFocusBox_, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(envFocusBox_, lv_color_black(), 0);
  lv_obj_set_style_border_opa(envFocusBox_, LV_OPA_COVER, 0); lv_obj_set_style_border_width(envFocusBox_, 2, 0);
  lv_obj_set_style_radius(envFocusBox_, 4, 0); lv_obj_set_style_pad_all(envFocusBox_, 0, 0);
  lv_obj_add_flag(envFocusBox_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* bottomRule = makeRule(scr, 14, 266, 372, 1);
  (void)bottomRule;
  hintLabel_ = makeLabel(scr, "焦点：DeepSeek", smallFont(), 16, 275);
  hint2Label_ = makeLabel(scr, "KEY 切换 / BOOT 详情", smallFont(), 0, 275);
  lv_obj_align(hint2Label_, LV_ALIGN_TOP_RIGHT, -16, 275);

  buildDetailUi();
  buildSettingsUi();
  buildEnvironmentUi();
  buildPhotoUi();
  buildPhotoInfoUi();
}

// Detail-page amount uses the same crisp seven-segment primitives as the clock.
// Keep up to six integer and six fractional digits; other shapes fall back to text.
namespace {
bool padDetailAmount(const char* amount, char out[14]) {
  if(!amount) return false;
  const char* dot = strchr(amount, '.');
  if(!dot || dot == amount) return false;
  const size_t whole = static_cast<size_t>(dot - amount);
  const size_t frac = strlen(dot + 1);
  if(whole > 6 || frac == 0 || frac > 6) return false;
  for(const char* p = amount; p < dot; ++p) if(*p < '0' || *p > '9') return false;
  for(const char* p = dot + 1; *p; ++p) if(*p < '0' || *p > '9') return false;
  memset(out, ' ', 13); out[13] = '\0';
  memcpy(out + 6 - whole, amount, whole);
  out[6] = '.';
  memcpy(out + 7, dot + 1, frac);
  // Remaining fractional cells stay spaces: do not invent extra precision.
  return true;
}
bool compactSegAmount(const char* amount, char out[16]) {
  if(!amount) return false;
  const char* dot = strchr(amount, '.');
  if(!dot || dot == amount) return false;
  const size_t whole = static_cast<size_t>(dot - amount);
  const size_t frac = strlen(dot + 1);
  const size_t len = strlen(amount);
  if(whole > 6 || frac == 0 || frac > 6 || len > 13) return false;
  for(const char* p = amount; p < dot; ++p) if(*p < '0' || *p > '9') return false;
  for(const char* p = dot + 1; *p; ++p) if(*p < '0' || *p > '9') return false;
  memcpy(out, amount, len + 1);
  return true;
}
// Dashboard readability prefers fewer, much larger glyphs on the xixiapi/API card.
// Round a non-negative decimal amount to cents (half-up on the 3rd fractional digit)
// for the main-card display only; the raw amount is kept in model, detail and logs.
bool formatCentsForDisplay(const char* amount, char* out, size_t cap) {
  if(!amount || !*amount) return false;
  const char* dot = strchr(amount, '.');
  const char* frac = dot ? dot + 1 : "";
  const size_t wholeLen = dot ? static_cast<size_t>(dot - amount) : strlen(amount);
  if(wholeLen == 0 || wholeLen > 6) return false;
  unsigned long whole = 0;
  for(size_t i = 0; i < wholeLen; ++i) { if(amount[i] < '0' || amount[i] > '9') return false; whole = whole * 10 + static_cast<unsigned>(amount[i] - '0'); }
  const size_t fracLen = strlen(frac);
  for(size_t i = 0; i < fracLen; ++i) if(frac[i] < '0' || frac[i] > '9') return false;
  int cents = 0;
  if(fracLen > 0) cents += (frac[0] - '0') * 10;
  if(fracLen > 1) cents += frac[1] - '0';
  if(fracLen > 2 && frac[2] >= '5') ++cents;
  whole += static_cast<unsigned long>(cents / 100); cents %= 100;
  if(whole > 999999UL) return false;
  const int n = snprintf(out, cap, "%lu.%02d", whole, cents);
  return n > 0 && static_cast<size_t>(n) < cap;
}
} // namespace

void Ui::buildDetailUi() {
  lv_obj_t* scr = lv_screen_active();
  detailRoot_ = lv_obj_create(scr);
  lv_obj_remove_style_all(detailRoot_);
  lv_obj_clear_flag(detailRoot_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(detailRoot_, 0, 0);
  lv_obj_set_size(detailRoot_, 400, 300);
  lv_obj_set_style_bg_opa(detailRoot_, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(detailRoot_, 0, 0);
  lv_obj_set_style_pad_all(detailRoot_, 0, 0);

  detailTitle_ = makeLabel(detailRoot_, "详情", titleFont(), 16, 10);
  detailTag_ = makeLabel(detailRoot_, "余额 01", smallFont(), 0, 11);
  lv_obj_align(detailTag_, LV_ALIGN_TOP_RIGHT, -16, 11);
  makeRule(detailRoot_, 14, 32, 372, 2);
  detailCaption_ = makeLabel(detailRoot_, "余额", smallFont(), 16, 55);
  detailAmountSeg_ = new SegRun(detailRoot_, "000000.000000", 16, 70, 20, 36, 3, 3, 7);
  detailAmountSeg_->set("");
  detailAmountSeg_->setVisible(false);
  detailNoValue_ = makeLabel(detailRoot_, "暂无数据", titleFont(), 16, 78);
  detailCurrency_ = makeLabel(detailRoot_, "", titleFont(), 310, 79);
  detailState_ = makeLabel(detailRoot_, "未配置", titleFont(), 16, 113);
  makeRule(detailRoot_, 14, 135, 372, 1);
  detailSource_ = makeLabel(detailRoot_, "来源 --", bodyFont(), 16, 142);
  detailLast_ = makeLabel(detailRoot_, "尚无成功记录", bodyFont(), 16, 164);
  detailNote_ = makeLabel(detailRoot_, "", smallFont(), 16, 187);
  detailGuard_ = makeLabel(detailRoot_, "", smallFont(), 16, 205);
  lv_label_set_long_mode(detailGuard_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(detailGuard_, 368);
  detailNoticeLabel_ = makeLabel(detailRoot_, "", titleFont(), 16, 224);
  makeRule(detailRoot_, 14, 266, 372, 1);
  detailHintLeft_ = makeLabel(detailRoot_, "KEY：返回   BOOT：刷新", smallFont(), 16, 275);
  detailHintRight_ = makeLabel(detailRoot_, "长按 BOOT：全部刷新", smallFont(), 0, 275);
  lv_obj_align(detailHintRight_, LV_ALIGN_TOP_RIGHT, -16, 275);
  lv_obj_add_flag(detailRoot_, LV_OBJ_FLAG_HIDDEN);
}

void Ui::showDetail(int index) {
  detailView_ = index == 1 ? 1 : 0;
  page_ = Page::Detail;
  detailNotice_[0] = '\0'; detailNoticeUntilMs_ = 0;
  if(!detailRoot_) return;
  const uint32_t n = lv_obj_get_child_count(lv_screen_active());
  for(uint32_t i = 0; i < n; ++i) {
    lv_obj_t* child = lv_obj_get_child(lv_screen_active(), i);
    if(child == detailRoot_) lv_obj_clear_flag(child, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(child, LV_OBJ_FLAG_HIDDEN);
  }
}

void Ui::showDashboard() {
  page_ = Page::Dashboard;
  if(!detailRoot_) return;
  const uint32_t n = lv_obj_get_child_count(lv_screen_active());
  for(uint32_t i = 0; i < n; ++i) {
    lv_obj_t* child = lv_obj_get_child(lv_screen_active(), i);
    if(child == detailRoot_ || child == settingsRoot_ || child == envRoot_ || child == photoRoot_ || child == photoInfoRoot_) lv_obj_add_flag(child, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(child, LV_OBJ_FLAG_HIDDEN);
  }
  hintIsTransient_ = false; hintUntilMs_ = 0;
  updateFocusStyle();
}


void Ui::buildEnvironmentUi() {
  lv_obj_t* scr = lv_screen_active();
  envRoot_ = lv_obj_create(scr);
  lv_obj_remove_style_all(envRoot_);
  lv_obj_clear_flag(envRoot_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(envRoot_, 0, 0);
  lv_obj_set_size(envRoot_, 400, 300);
  lv_obj_set_style_bg_opa(envRoot_, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(envRoot_, 0, 0);
  lv_obj_set_style_pad_all(envRoot_, 0, 0);

  envTitle_ = makeLabel(envRoot_, "温湿度历史", titleFont(), 16, 10);
  envTag_ = makeLabel(envRoot_, "TF · 近1小时", smallFont(), 0, 11);
  lv_obj_align(envTag_, LV_ALIGN_TOP_RIGHT, -16, 11);
  makeRule(envRoot_, 14, 32, 372, 2);

  // Top summary: large wall clock plus big seven-segment temperature / humidity.
  envDate_ = makeLabel(envRoot_, "----", smallFont(), 16, 38);
  envClockSeg_ = new SegView(envRoot_, 0, false, 18, 30, 3, 2, 5, 16, 52);
  envClockSeg_->set("        ");
  envTempCaption_ = makeLabel(envRoot_, "温度 ℃", smallFont(), 166, 38);
  envTempSeg_ = new SegView(envRoot_, 0, false, 18, 30, 3, 2, 5, 166, 52);
  envTempSeg_->set(" --.-");
  envHumCaption_ = makeLabel(envRoot_, "湿度 %", smallFont(), 258, 38);
  envHumSeg_ = new SegView(envRoot_, 0, false, 18, 30, 3, 2, 5, 258, 52);
  envHumSeg_->set(" --.-");
  makeRule(envRoot_, 14, 84, 372, 1);

  envTempInfo_ = makeLabel(envRoot_, "", smallFont(), 16, 88);
  envHumInfo_ = makeLabel(envRoot_, "", smallFont(), 16, 140);
  auto makePlot = [&](int y, lv_obj_t*& plot, lv_obj_t*& line, lv_point_precise_t* pts) {
    plot = lv_obj_create(envRoot_);
    lv_obj_remove_style_all(plot);
    lv_obj_clear_flag(plot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(plot, 80, y); lv_obj_set_size(plot, 304, 36);
    lv_obj_set_style_bg_color(plot, lv_color_white(), 0); lv_obj_set_style_bg_opa(plot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(plot, lv_color_black(), 0); lv_obj_set_style_border_opa(plot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(plot, 1, 0); lv_obj_set_style_radius(plot, 0, 0); lv_obj_set_style_pad_all(plot, 0, 0);
    line = lv_line_create(plot);
    lv_obj_remove_style_all(line);
    lv_obj_set_pos(line, 0, 0); lv_obj_set_size(line, 304, 36);
    lv_obj_set_style_line_color(line, lv_color_black(), 0); lv_obj_set_style_line_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_style_line_width(line, 2, 0); lv_obj_set_style_line_rounded(line, false, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_TRANSP, 0); lv_obj_set_style_border_width(line, 0, 0);
    lv_line_set_points_mutable(line, pts, 0);
    lv_obj_add_flag(line, LV_OBJ_FLAG_HIDDEN);
  };
  makePlot(100, envTempPlot_, envTempLine_, envTempPts_);
  makePlot(152, envHumPlot_, envHumLine_, envHumPts_);
  envAxisStart_ = makeLabel(envRoot_, "", smallFont(), 80, 191);
  envAxisEnd_ = makeLabel(envRoot_, "", smallFont(), 0, 191);
  lv_obj_align(envAxisEnd_, LV_ALIGN_TOP_RIGHT, -16, 191);
  makeRule(envRoot_, 14, 207, 372, 1);
  envLogTitle_ = makeLabel(envRoot_, "", smallFont(), 16, 210);
  for(int i = 0; i < 3; ++i) envLogRow_[i] = makeLabel(envRoot_, "", smallFont(), 16, 225 + i * 13);
  makeRule(envRoot_, 14, 266, 372, 1);
  envHintLeft_ = makeLabel(envRoot_, "KEY：返回   BOOT：范围", smallFont(), 16, 275);
  envHintRight_ = makeLabel(envRoot_, "长按 BOOT：翻页", smallFont(), 0, 275);
  lv_obj_align(envHintRight_, LV_ALIGN_TOP_RIGHT, -16, 275);
  lv_obj_add_flag(envRoot_, LV_OBJ_FLAG_HIDDEN);
}

void Ui::showEnvironment() {
  page_ = Page::Environment;
  envRangeIdx_ = 0; envLogPage_ = 0; envDirty_ = true; envReloadRequested_ = true;
  if(!envRoot_) return;
  const uint32_t n = lv_obj_get_child_count(lv_screen_active());
  for(uint32_t i = 0; i < n; ++i) {
    lv_obj_t* child = lv_obj_get_child(lv_screen_active(), i);
    if(child == envRoot_) lv_obj_clear_flag(child, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(child, LV_OBJ_FLAG_HIDDEN);
  }
}

void Ui::buildPhotoUi() {
  lv_obj_t* scr = lv_screen_active();
  photoRoot_ = lv_obj_create(scr);
  lv_obj_remove_style_all(photoRoot_);
  lv_obj_clear_flag(photoRoot_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(photoRoot_, 0, 0);
  lv_obj_set_size(photoRoot_, 400, 300);
  lv_obj_set_style_bg_color(photoRoot_, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(photoRoot_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(photoRoot_, 0, 0);
  lv_obj_set_style_pad_all(photoRoot_, 0, 0);
  photoTitle_ = makeLabel(photoRoot_, "单色相框", titleFont(), 16, 12);
  photoTag_ = makeLabel(photoRoot_, "400×300 · 1-bit", smallFont(), 0, 13);
  lv_obj_align(photoTag_, LV_ALIGN_TOP_RIGHT, -16, 13);
  makeRule(photoRoot_, 14, 40, 372, 2);
  photoHeadline_ = makeLabel(photoRoot_, "", titleFont(), 16, 108);
  lv_obj_set_width(photoHeadline_, 368);
  lv_obj_set_style_text_align(photoHeadline_, LV_TEXT_ALIGN_CENTER, 0);
  photoDetail_ = makeLabel(photoRoot_, "", smallFont(), 24, 150);
  lv_obj_set_width(photoDetail_, 352);
  lv_obj_set_style_text_align(photoDetail_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(photoDetail_, LV_LABEL_LONG_MODE_WRAP);
  makeRule(photoRoot_, 14, 266, 372, 1);
  photoHint_ = makeLabel(photoRoot_, "KEY长按:返回  KEY:上一张  BOOT:下一张  BOOT长按:暂停", smallFont(), 16, 275);
  lv_obj_set_width(photoHint_, 368);

  lv_obj_add_flag(photoRoot_, LV_OBJ_FLAG_HIDDEN);
}

void Ui::showPhotoStatus(PhotoStatus status, const char* detail) {
  page_ = Page::Photo;
  photoImageMode_ = false;
  photoContent_ = PhotoContent::Status;
  photoLastStatus_ = status;
  photoAlbumIndex_ = 0; photoAlbumTotal_ = 0;
  if(detail) { strncpy(photoStatusDetail_, detail, sizeof(photoStatusDetail_) - 1); photoStatusDetail_[sizeof(photoStatusDetail_) - 1] = '\0'; }
  else photoStatusDetail_[0] = '\0';
  applyPhotoContent();
}

void Ui::showPhotoPage() {
  enterPhotoRequest_ = true;
  showPhotoStatus(PhotoStatus::Loading);
}

void Ui::leavePhoto() {
  photoImageMode_ = false;
  showDashboard();
  if(lv_screen_active()) lv_obj_invalidate(lv_screen_active());
}

void Ui::showPhotoImage(const uint8_t* i1, bool paused, uint16_t albumIndex, uint16_t albumTotal) {
  if(!i1) return;
  page_ = Page::Photo;
  photoContent_ = PhotoContent::Image;
  photoFrame_ = i1;
  photoPaused_ = paused;
  photoAlbumIndex_ = albumIndex; photoAlbumTotal_ = albumTotal;
  applyPhotoContent();
}

void Ui::photoStatusText(PhotoStatus status, const char* detail, const char*& title, const char*& body) const {
  switch(status) {
    case PhotoStatus::Loading: title = L("正在载入相框…", "LOADING PHOTO..."); body = L("请稍候", "Please wait"); break;
    case PhotoStatus::Empty: title = L("相框里还没有图片", "NO PHOTOS YET"); body = L("请用上位机上传 400×300 单色 BMP", "Upload a 400×300 1-bit BMP from the PC manager"); break;
    case PhotoStatus::NoCard: title = L("SD 卡未就绪", "SD CARD NOT READY"); body = L("请检查 TF 卡，稍后重试", "Check the TF card and try again"); break;
    case PhotoStatus::Invalid: title = L("没有可显示的图片", "NO DISPLAYABLE IMAGE"); body = L("BMP 校验失败：需要 400×300 1-bit", "BMP check failed: 400×300 1-bit required"); break;
    default: title = L("相框暂时无法显示", "PHOTO FRAME UNAVAILABLE"); body = (detail && detail[0]) ? detail : L("请稍后重试", "Please try again later"); break;
  }
}

namespace {
constexpr int kInfoIconW = 22;
constexpr int kInfoIconH = 18;
constexpr int kInfoIconStride = 3;
constexpr int kInfoIconSlotBytes = 64; // 8-byte palette + 3x18 pixels + alignment padding

void infoIconPx(uint8_t* buf, int x, int y, bool black) {
  if(x < 0 || x >= kInfoIconW || y < 0 || y >= kInfoIconH) return;
  uint8_t& cell = buf[8 + y * kInfoIconStride + (x >> 3)];
  const uint8_t mask = static_cast<uint8_t>(0x80u >> (x & 7));
  if(black) cell &= static_cast<uint8_t>(~mask); else cell |= mask;
}
void infoIconClear(uint8_t* buf) { memset(buf + 8, 0xFF, kInfoIconStride * kInfoIconH); }
void infoIconRect(uint8_t* buf, int x0, int y0, int x1, int y1, bool black) {
  for(int y = y0; y <= y1; ++y) for(int x = x0; x <= x1; ++x) infoIconPx(buf, x, y, black);
}
void infoIconHLine(uint8_t* buf, int x0, int x1, int y, bool black) { infoIconRect(buf, x0, y, x1, y, black); }
void infoIconCircle(uint8_t* buf, float cx, float cy, float r, bool black) {
  const float r2 = r * r;
  for(int y = 0; y < kInfoIconH; ++y) for(int x = 0; x < kInfoIconW; ++x) {
    const float dx = (x + 0.5f) - cx, dy = (y + 0.5f) - cy;
    if(dx * dx + dy * dy <= r2) infoIconPx(buf, x, y, black);
  }
}
void infoIconThickLine(uint8_t* buf, float x0, float y0, float x1, float y1, float halfW, bool black) {
  const float vx = x1 - x0, vy = y1 - y0; const float len2 = vx * vx + vy * vy;
  if(len2 <= 0.0001f) return;
  for(int y = 0; y < kInfoIconH; ++y) for(int x = 0; x < kInfoIconW; ++x) {
    const float px = (x + 0.5f) - x0, py = (y + 0.5f) - y0;
    float t = (px * vx + py * vy) / len2; if(t < 0.0f) t = 0.0f; else if(t > 1.0f) t = 1.0f;
    const float dx = px - t * vx, dy = py - t * vy;
    if(dx * dx + dy * dy <= halfW * halfW) infoIconPx(buf, x, y, black);
  }
}

void infoIconThermo(uint8_t* buf) {
  infoIconClear(buf);
  infoIconRect(buf, 9, 1, 12, 11, true);
  infoIconPx(buf, 9, 1, false); infoIconPx(buf, 12, 1, false);
  infoIconRect(buf, 10, 2, 11, 10, false);
  infoIconCircle(buf, 10.5f, 13.0f, 4.05f, true);
  infoIconCircle(buf, 10.5f, 13.0f, 2.55f, false);
  infoIconRect(buf, 10, 6, 11, 12, true);
  infoIconCircle(buf, 10.5f, 13.0f, 1.5f, true);
  infoIconHLine(buf, 14, 15, 3, true);
  infoIconHLine(buf, 14, 15, 5, true);
  infoIconHLine(buf, 14, 15, 7, true);
}
void infoIconDrop(uint8_t* buf) {
  infoIconClear(buf);
  const float cx = 10.5f, cy = 12.2f, radius = 4.7f;
  for(int y = 0; y < kInfoIconH; ++y) for(int x = 0; x < kInfoIconW; ++x) {
    const float px = x + 0.5f, py = y + 0.5f, dx = px - cx, dy = py - cy;
    const bool body = dx * dx + dy * dy <= radius * radius;
    const bool taper = py >= 1.0f && py < cy && fabsf(dx) <= (py - 1.0f) * 0.43f + 0.25f;
    if(body || taper) infoIconPx(buf, x, y, true);
  }
  infoIconThickLine(buf, 8.0f, 9.4f, 7.2f, 12.0f, 0.55f, false);
  infoIconCircle(buf, 8.0f, 8.5f, 0.9f, false);
}
void infoIconBattery(uint8_t* buf, bool valid, int percent) {
  infoIconClear(buf);
  infoIconRect(buf, 2, 4, 18, 14, true);
  infoIconRect(buf, 3, 5, 17, 13, false);
  infoIconRect(buf, 19, 7, 20, 10, true);
  if(valid) {
    int p = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
    const int fill = (p * 15 + 50) / 100;
    if(fill > 0) infoIconRect(buf, 3, 5, 3 + fill - 1, 13, true);
  }
}
void infoIconWifi(uint8_t* buf, bool available) {
  infoIconClear(buf);
  const float cx = 10.5f, cy = 15.1f;
  for(int y = 0; y < kInfoIconH; ++y) for(int x = 0; x < kInfoIconW; ++x) {
    const float dx = (x + 0.5f) - cx, dy = (y + 0.5f) - cy;
    if(dy < -0.5f && fabsf(dx) <= -dy * 1.25f) {
      const float r = sqrtf(dx * dx + dy * dy);
      if(fabsf(r - 9.5f) <= 0.95f || fabsf(r - 6.6f) <= 0.95f || fabsf(r - 3.7f) <= 0.95f) infoIconPx(buf, x, y, true);
    }
  }
  infoIconCircle(buf, 10.5f, 15.0f, 1.6f, true);
  if(!available) {
    infoIconThickLine(buf, 2.0f, 2.0f, 19.5f, 16.5f, 2.4f, false);
    infoIconThickLine(buf, 2.0f, 2.0f, 19.5f, 16.5f, 0.9f, true);
  }
}
// state: 0=image, 1=paused, 2=empty, 3=loading, 4=invalid, 5=no card, 6=error
void infoIconPhoto(uint8_t* buf, int state) {
  infoIconClear(buf);
  if(state == 5) {
    // memory card icon with diagonal slash
    infoIconRect(buf, 5, 2, 16, 15, true);
    infoIconRect(buf, 6, 3, 15, 14, false);
    infoIconRect(buf, 7, 4, 7, 6, true); infoIconRect(buf, 9, 4, 9, 6, true); infoIconRect(buf, 11, 4, 11, 6, true); infoIconRect(buf, 13, 4, 13, 6, true);
    infoIconThickLine(buf, 4.0f, 3.0f, 17.0f, 14.0f, 2.0f, false);
    infoIconThickLine(buf, 4.0f, 3.0f, 17.0f, 14.0f, 0.8f, true);
    return;
  }
  infoIconRect(buf, 2, 2, 19, 15, true);
  infoIconRect(buf, 3, 3, 18, 14, false);
  if(state == 0 || state == 1) {
    infoIconCircle(buf, 14.6f, 6.5f, 1.7f, true);
    for(int y = 3; y <= 14; ++y) for(int x = 3; x <= 18; ++x) {
      const float px = x + 0.5f, py = y + 0.5f;
      const bool m1 = py >= 7.0f && fabsf(px - 9.5f) <= (py - 6.8f) * 0.95f;
      const bool m2 = py >= 10.5f && fabsf(px - 15.0f) <= (py - 10.0f) * 0.9f;
      if(m1 || m2) infoIconPx(buf, x, y, true);
    }
  }
  if(state == 1) {
    // small pause badge overlaid on the lower-right of the photo icon
    infoIconRect(buf, 11, 0, 21, 10, false);
    infoIconRect(buf, 12, 1, 20, 9, true);
    infoIconRect(buf, 13, 2, 19, 8, false);
    infoIconRect(buf, 14, 3, 15, 7, true);
    infoIconRect(buf, 17, 3, 18, 7, true);
  } else if(state == 3) {
    infoIconCircle(buf, 7.7f, 9.5f, 1.0f, true); infoIconCircle(buf, 11.0f, 9.5f, 1.0f, true); infoIconCircle(buf, 14.3f, 9.5f, 1.0f, true);
  } else if(state == 4 || state == 6) {
    infoIconThickLine(buf, 3.0f, 3.0f, 18.0f, 14.0f, 2.1f, false);
    infoIconThickLine(buf, 3.0f, 3.0f, 18.0f, 14.0f, 0.85f, true);
  }
}
void infoIconRender(lv_obj_t* canvas, uint8_t* buf, int index, int key) {
  if(index == 0) infoIconThermo(buf);
  else if(index == 1) infoIconDrop(buf);
  else if(index == 2) infoIconBattery(buf, key > 0, key > 0 ? key - 1 : 0);
  else if(index == 3) infoIconWifi(buf, key != 0);
  else infoIconPhoto(buf, key);
  lv_canvas_set_buffer(canvas, buf, kInfoIconW, kInfoIconH, LV_COLOR_FORMAT_I1);
  lv_obj_invalidate(canvas);
}
} // namespace

void Ui::buildPhotoInfoUi() {
  lv_obj_t* scr = lv_screen_active();
  photoInfoRoot_ = lv_obj_create(scr);
  lv_obj_remove_style_all(photoInfoRoot_);
  lv_obj_clear_flag(photoInfoRoot_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(photoInfoRoot_, 0, 0);
  lv_obj_set_size(photoInfoRoot_, 400, 300);
  lv_obj_set_style_bg_color(photoInfoRoot_, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(photoInfoRoot_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(photoInfoRoot_, 0, 0);
  lv_obj_set_style_pad_all(photoInfoRoot_, 0, 0);

  // Top bar: large clock centered in the left area; date/weekday and lunar
  // remain at their original font sizes, right-aligned as a two-line block.
  photoInfoClock_ = makeLabel(photoInfoRoot_, "--:--:--", &uiFont36, 4, 8);
  lv_obj_set_width(photoInfoClock_, 226);
  lv_obj_set_style_text_align(photoInfoClock_, LV_TEXT_ALIGN_CENTER, 0);
  photoInfoDate_ = makeLabel(photoInfoRoot_, "", bodyFont(), 232, 4);
  lv_obj_set_width(photoInfoDate_, 160);
  lv_obj_set_style_text_align(photoInfoDate_, LV_TEXT_ALIGN_RIGHT, 0);
  photoInfoLunar_ = makeLabel(photoInfoRoot_, "", smallFont(), 232, 21);
  lv_obj_set_width(photoInfoLunar_, 160);
  lv_obj_set_style_text_align(photoInfoLunar_, LV_TEXT_ALIGN_RIGHT, 0);
  makeRule(photoInfoRoot_, 4, 42, 392, 1);

  auto makeBox = [&](lv_obj_t* parent, int x, int y, int w, int h, bool border) -> lv_obj_t* {
    lv_obj_t* b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(b, lv_color_black(), 0);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, border ? 1 : 0, 0);
    lv_obj_set_style_radius(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    return b;
  };

  // Left instrument column: 64 x 248 outer, 62 x 246 content. No vertical title;
  // five stacked icon + numeric cells (temperature, humidity, battery, WiFi RSSI, album).
  lv_obj_t* leftFrame = makeBox(photoInfoRoot_, 1, 47, 64, 248, true);
  lv_color32_t iconBlack{}; iconBlack.blue = 0; iconBlack.green = 0; iconBlack.red = 0; iconBlack.alpha = 0xFF;
  lv_color32_t iconWhite{}; iconWhite.blue = 255; iconWhite.green = 255; iconWhite.red = 255; iconWhite.alpha = 0xFF;
  void* iconRaw = heap_caps_malloc(5u * kInfoIconSlotBytes + 16u, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if(!iconRaw) iconRaw = malloc(5u * kInfoIconSlotBytes + 16u);
  uint8_t* iconBase = nullptr;
  if(iconRaw) {
    photoInfoIconAlloc_ = static_cast<uint8_t*>(iconRaw);
    iconBase = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(iconRaw) + 3u) & ~static_cast<uintptr_t>(3u));
  } else Serial.println("[ui] photo info icon allocation failed");
  for(int i = 0; i < 5; ++i) {
    if(iconBase) {
      uint8_t* buf = iconBase + i * kInfoIconSlotBytes;
      memset(buf, 0, kInfoIconSlotBytes);
      photoInfoIconBufs_[i] = buf;
      lv_obj_t* c = lv_canvas_create(leftFrame);
      lv_obj_set_pos(c, 20, 20 + i * 42);
      lv_obj_set_style_border_width(c, 0, 0);
      lv_obj_set_style_pad_all(c, 0, 0);
      lv_obj_set_style_radius(c, 0, 0);
      lv_canvas_set_buffer(c, buf, kInfoIconW, kInfoIconH, LV_COLOR_FORMAT_I1);
      lv_obj_set_size(c, kInfoIconW, kInfoIconH);
      lv_canvas_set_palette(c, 0, iconBlack);
      lv_canvas_set_palette(c, 1, iconWhite);
      photoInfoIcons_[i] = c;
    }
    lv_obj_t* v = makeLabel(leftFrame, "--", bodyFont(), 0, 38 + i * 42);
    lv_obj_set_width(v, 62);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_CENTER, 0);
    photoInfoValues_[i] = v;
  }
  for(int i = 0; i < 4; ++i) makeRule(leftFrame, 12, 59 + i * 42, 38, 1);

  // Right photo frame and canvas coordinates are unchanged (330 x 248 border; 328 x 246 inner).
  makeBox(photoInfoRoot_, 67, 47, 330, 248, true);
  constexpr int kPhotoW = 328, kPhotoH = 246;
  const uint32_t stride = lv_draw_buf_width_to_stride(kPhotoW, LV_COLOR_FORMAT_I1);
  const size_t bytes = 8u + static_cast<size_t>(stride) * static_cast<size_t>(kPhotoH) + 16u;
  void* raw = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if(!raw) raw = malloc(bytes);
  if(raw) {
    uint8_t* aligned = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(raw) + 3u) & ~static_cast<uintptr_t>(3u));
    photoInfoCanvasAlloc_ = static_cast<uint8_t*>(raw);
    photoInfoCanvasBuf_ = aligned;
    photoInfoCanvasStride_ = stride;
    photoInfoCanvas_ = lv_canvas_create(photoInfoRoot_);
    lv_obj_set_pos(photoInfoCanvas_, 68, 48);
    lv_obj_set_style_border_width(photoInfoCanvas_, 0, 0);
    lv_obj_set_style_pad_all(photoInfoCanvas_, 0, 0);
    lv_obj_set_style_radius(photoInfoCanvas_, 0, 0);
    lv_canvas_set_buffer(photoInfoCanvas_, photoInfoCanvasBuf_, kPhotoW, kPhotoH, LV_COLOR_FORMAT_I1);
    lv_obj_set_size(photoInfoCanvas_, kPhotoW, kPhotoH);
    lv_color32_t black{}; black.blue = 0; black.green = 0; black.red = 0; black.alpha = 0xFF;
    lv_color32_t white{}; white.blue = 255; white.green = 255; white.red = 255; white.alpha = 0xFF;
    lv_canvas_set_palette(photoInfoCanvas_, 0, black);
    lv_canvas_set_palette(photoInfoCanvas_, 1, white);
    lv_obj_add_flag(photoInfoCanvas_, LV_OBJ_FLAG_HIDDEN);
    Serial.printf("[ui] photo info canvas buf=%u bytes stride=%u\n", static_cast<unsigned>(bytes), static_cast<unsigned>(stride));
  } else {
    Serial.println("[ui] photo info canvas allocation failed");
  }

  photoInfoErrTitle_ = makeLabel(photoInfoRoot_, "", titleFont(), 68, 144);
  lv_obj_set_width(photoInfoErrTitle_, 328);
  lv_obj_set_style_text_align(photoInfoErrTitle_, LV_TEXT_ALIGN_CENTER, 0);
  photoInfoErrDetail_ = makeLabel(photoInfoRoot_, "", smallFont(), 84, 176);
  lv_obj_set_width(photoInfoErrDetail_, 296);
  lv_obj_set_style_text_align(photoInfoErrDetail_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(photoInfoErrDetail_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_add_flag(photoInfoErrTitle_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(photoInfoErrDetail_, LV_OBJ_FLAG_HIDDEN);

  // Pause badge inside the right photo area: same 1-bit frame/field/two bars as raw mode.
  photoInfoPause_ = makeBox(photoInfoRoot_, 363, 54, 28, 24, true);
  auto makeBar = [&](int x, int y, int w, int h) {
    lv_obj_t* bar = makeBox(photoInfoPause_, x, y, w, h, false);
    lv_obj_set_style_bg_color(bar, lv_color_black(), 0);
    return bar;
  };
  makeBar(9, 5, 4, 12);
  makeBar(16, 5, 4, 12);
  lv_obj_add_flag(photoInfoPause_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(photoInfoRoot_, LV_OBJ_FLAG_HIDDEN);
  updatePhotoInfo();
}

void Ui::showPhotoInfoRootOnly() {
  if(!photoInfoRoot_) return;
  const uint32_t n = lv_obj_get_child_count(lv_screen_active());
  for(uint32_t i = 0; i < n; ++i) {
    lv_obj_t* child = lv_obj_get_child(lv_screen_active(), i);
    if(child == photoInfoRoot_) lv_obj_clear_flag(child, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(child, LV_OBJ_FLAG_HIDDEN);
  }
}

void Ui::updatePhotoInfo() {
  if(!photoInfoRoot_) return;
  char clock[16], dateLine[40], lunarLine[48];
  static const char* kWdZh[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
  static const char* kWdEn[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  if(photoClockValid_) {
    int wd = photoWeekday_;
    if(wd < 0 || wd > 6) wd = 0;
    snprintf(clock, sizeof(clock), "%02u:%02u:%02u", static_cast<unsigned>(photoHour_), static_cast<unsigned>(photoMinute_), static_cast<unsigned>(photoSecond_));
    snprintf(dateLine, sizeof(dateLine), "%04d-%02u-%02u  %s", static_cast<int>(photoYear_), static_cast<unsigned>(photoMonth_), static_cast<unsigned>(photoDay_), language_ == 1 ? kWdEn[wd] : kWdZh[wd]);
    LunarDate ld{};
    if(solarToLunar(static_cast<int>(photoYear_), static_cast<int>(photoMonth_), static_cast<int>(photoDay_), ld)) {
      if(language_ == 1) formatLunarEn(ld, lunarLine, sizeof(lunarLine)); else formatLunarZh(ld, lunarLine, sizeof(lunarLine));
    } else {
      snprintf(lunarLine, sizeof(lunarLine), "%s", L("农历 --", "Lunar --"));
    }
  } else {
    snprintf(clock, sizeof(clock), "--:--:--");
    snprintf(dateLine, sizeof(dateLine), "%s", "RTC --");
    snprintf(lunarLine, sizeof(lunarLine), "%s", L("农历 --", "Lunar --"));
  }
  setTextIfChanged(photoInfoClock_, lastPhotoInfoClock_, sizeof(lastPhotoInfoClock_), clock);
  setTextIfChanged(photoInfoDate_, lastPhotoInfoDate_, sizeof(lastPhotoInfoDate_), dateLine);
  setTextIfChanged(photoInfoLunar_, lastPhotoInfoLunar_, sizeof(lastPhotoInfoLunar_), lunarLine);

  char values[5][24];
  if(photoEnvValid_) {
    snprintf(values[0], sizeof(values[0]), "%.1f℃", static_cast<double>(photoTempC_));
    snprintf(values[1], sizeof(values[1]), "%.0f%%", static_cast<double>(photoHumidity_));
  } else { snprintf(values[0], sizeof(values[0]), "--"); snprintf(values[1], sizeof(values[1]), "--"); }
  int batteryPct = photoBatteryPercent_;
  if(batteryPct < 0) batteryPct = 0; else if(batteryPct > 100) batteryPct = 100;
  if(photoBatteryValid_ && photoBatteryPercent_ >= 0) snprintf(values[2], sizeof(values[2]), "%d%%", photoBatteryPercent_);
  else snprintf(values[2], sizeof(values[2]), "--");
  const bool wifiHasSignal = photoWifiConfigured_ && photoWifiLastRssi_ < 0;
  if(wifiHasSignal) snprintf(values[3], sizeof(values[3]), "%ddBm", static_cast<int>(photoWifiLastRssi_));
  else snprintf(values[3], sizeof(values[3]), "--");

  int iconKey[5] = {0, 0, (photoBatteryValid_ && photoBatteryPercent_ >= 0) ? (1 + batteryPct) : 0, wifiHasSignal ? 1 : 0, 2};
  if(photoContent_ == PhotoContent::Image) {
    if(photoAlbumTotal_ > 0) snprintf(values[4], sizeof(values[4]), "%u/%u", static_cast<unsigned>(photoAlbumIndex_), static_cast<unsigned>(photoAlbumTotal_));
    else snprintf(values[4], sizeof(values[4]), "--");
    iconKey[4] = photoPaused_ ? 1 : 0;
  } else if(photoContent_ == PhotoContent::Status) {
    switch(photoLastStatus_) {
      case PhotoStatus::Loading: iconKey[4] = 3; snprintf(values[4], sizeof(values[4]), "--"); break;
      case PhotoStatus::Empty: iconKey[4] = 2; snprintf(values[4], sizeof(values[4]), "0"); break;
      case PhotoStatus::NoCard: iconKey[4] = 5; snprintf(values[4], sizeof(values[4]), "--"); break;
      case PhotoStatus::Invalid: iconKey[4] = 4; snprintf(values[4], sizeof(values[4]), "!"); break;
      default: iconKey[4] = 6; snprintf(values[4], sizeof(values[4]), "!"); break;
    }
  } else {
    iconKey[4] = 2; snprintf(values[4], sizeof(values[4]), "--");
  }
  for(int i = 0; i < 5; ++i) {
    setTextIfChanged(photoInfoValues_[i], lastPhotoInfoValues_[i], sizeof(lastPhotoInfoValues_[i]), values[i]);
    if(photoInfoIcons_[i] && photoInfoIconBufs_[i] && photoInfoIconKey_[i] != iconKey[i]) {
      infoIconRender(photoInfoIcons_[i], photoInfoIconBufs_[i], i, iconKey[i]);
      photoInfoIconKey_[i] = static_cast<int16_t>(iconKey[i]);
    }
  }
}

void Ui::renderRawPhotoImage() {
  if(!photoFrame_) { photoImageMode_ = false; return; }
  photoImageMode_ = true;
  uint8_t* pix = drawBuf_ + 8;
  memcpy(pix, photoFrame_, cfg::kFrameBytes);
  if(photoPaused_) {
    // Original full-screen pause badge: unchanged pixel geometry and appearance.
    auto fill = [&](int x, int y, int w, int h, bool white) {
      for(int yy = y; yy < y + h; ++yy) for(int xx = x; xx < x + w; ++xx) {
        if(xx < 0 || yy < 0 || xx >= cfg::kScreenW || yy >= cfg::kScreenH) continue;
        uint8_t& b = pix[yy * (cfg::kScreenW / 8) + xx / 8]; const uint8_t mask = static_cast<uint8_t>(0x80u >> (xx & 7)); if(white) b |= mask; else b &= static_cast<uint8_t>(~mask);
      }
    };
    fill(366, 6, 28, 24, false); fill(367, 7, 26, 22, true);
    fill(376, 12, 4, 12, false); fill(383, 12, 4, 12, false);
  }
  const uint32_t n = lv_obj_get_child_count(lv_screen_active());
  for(uint32_t i = 0; i < n; ++i) lv_obj_add_flag(lv_obj_get_child(lv_screen_active(), i), LV_OBJ_FLAG_HIDDEN);
  if(panel_) panel_->show(drawBuf_ + 8);
}

void Ui::renderRawPhotoStatus() {
  photoImageMode_ = false;
  const char* title = ""; const char* body = "";
  photoStatusText(photoLastStatus_, photoStatusDetail_, title, body);
  if(photoHeadline_) lv_label_set_text(photoHeadline_, title);
  if(photoDetail_) lv_label_set_text(photoDetail_, body);
  if(photoRoot_) {
    const uint32_t n = lv_obj_get_child_count(lv_screen_active());
    for(uint32_t i = 0; i < n; ++i) {
      lv_obj_t* child = lv_obj_get_child(lv_screen_active(), i);
      if(child == photoRoot_) lv_obj_clear_flag(child, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(child, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_invalidate(photoRoot_);
  }
}

void Ui::renderInfoPhotoImage() {
  photoImageMode_ = false;
  showPhotoInfoRootOnly();
  if(!photoInfoRoot_) return;
  updatePhotoInfo();
  if(photoInfoErrTitle_) lv_obj_add_flag(photoInfoErrTitle_, LV_OBJ_FLAG_HIDDEN);
  if(photoInfoErrDetail_) lv_obj_add_flag(photoInfoErrDetail_, LV_OBJ_FLAG_HIDDEN);
  if(photoInfoPause_) { if(photoPaused_) lv_obj_clear_flag(photoInfoPause_, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(photoInfoPause_, LV_OBJ_FLAG_HIDDEN); }
  if(!photoInfoCanvas_ || !photoInfoCanvasBuf_ || !photoFrame_) {
    if(photoInfoCanvas_) lv_obj_add_flag(photoInfoCanvas_, LV_OBJ_FLAG_HIDDEN);
    if(photoInfoPause_) lv_obj_add_flag(photoInfoPause_, LV_OBJ_FLAG_HIDDEN);
    if(photoInfoErrTitle_) { lv_label_set_text(photoInfoErrTitle_, L("显示缓冲区不足", "DISPLAY BUFFER UNAVAILABLE")); lv_obj_clear_flag(photoInfoErrTitle_, LV_OBJ_FLAG_HIDDEN); }
    if(photoInfoErrDetail_) { lv_label_set_text(photoInfoErrDetail_, L("无法缩放当前图片", "Unable to scale this photo")); lv_obj_clear_flag(photoInfoErrDetail_, LV_OBJ_FLAG_HIDDEN); }
    lv_obj_invalidate(photoInfoRoot_);
    return;
  }
  // Uniform 0.82x scale (400*0.82 = 328, 300*0.82 = 246), no crop. On real dithered
  // 1-bit sources, box-average thresholding lost mid-tones and broke small glyph strokes;
  // error diffusion/ordered dither added speckle. Center-sampled nearest keeps the source's
  // dither texture and edge crispness. We sample only and leave frame_ untouched.
  uint8_t* dstBase = static_cast<uint8_t*>(lv_draw_buf_goto_xy(lv_canvas_get_draw_buf(photoInfoCanvas_), 0, 0));
  constexpr int kOutW = 328, kOutH = 246;
  for(int y = 0; y < kOutH; ++y) {
    uint8_t* drow = dstBase + static_cast<uint32_t>(y) * photoInfoCanvasStride_;
    memset(drow, 0, (kOutW + 7) / 8);
    const int sy = (50 * y + 25) / 41; // center of dest pixel mapped to source row, 0..299
    const uint8_t* srow = photoFrame_ + sy * 50; // source stride is 400/8 bytes
    for(int x = 0; x < kOutW; ++x) {
      const int sx = (50 * x + 25) / 41; // 0..399
      if(srow[sx >> 3] & static_cast<uint8_t>(0x80u >> (sx & 7))) drow[x >> 3] |= static_cast<uint8_t>(0x80u >> (x & 7));
    }
  }
  lv_obj_clear_flag(photoInfoCanvas_, LV_OBJ_FLAG_HIDDEN);
  // Re-seating the canvas through the public API drops any cached decoded image
  // (palette bytes and pixels live in our PSRAM buffer, which is not cleared here).
  lv_canvas_set_buffer(photoInfoCanvas_, photoInfoCanvasBuf_, 328, 246, LV_COLOR_FORMAT_I1);
  lv_obj_invalidate(photoInfoCanvas_);
  lv_obj_invalidate(photoInfoRoot_);
}

void Ui::renderInfoPhotoStatus() {
  photoImageMode_ = false;
  showPhotoInfoRootOnly();
  if(!photoInfoRoot_) return;
  updatePhotoInfo();
  const char* title = ""; const char* body = "";
  photoStatusText(photoLastStatus_, photoStatusDetail_, title, body);
  if(photoInfoCanvas_) lv_obj_add_flag(photoInfoCanvas_, LV_OBJ_FLAG_HIDDEN);
  if(photoInfoPause_) lv_obj_add_flag(photoInfoPause_, LV_OBJ_FLAG_HIDDEN);
  if(photoInfoErrTitle_) { lv_label_set_text(photoInfoErrTitle_, title); lv_obj_clear_flag(photoInfoErrTitle_, LV_OBJ_FLAG_HIDDEN); }
  if(photoInfoErrDetail_) { lv_label_set_text(photoInfoErrDetail_, body); lv_obj_clear_flag(photoInfoErrDetail_, LV_OBJ_FLAG_HIDDEN); }
  lv_obj_invalidate(photoInfoRoot_);
}

void Ui::applyPhotoContent() {
  if(page_ != Page::Photo) { photoImageMode_ = false; return; }
  if(photoContent_ == PhotoContent::Image) {
    if(photoUiMode_ == 0) renderRawPhotoImage(); else renderInfoPhotoImage();
  } else if(photoContent_ == PhotoContent::Status) {
    if(photoUiMode_ == 0) renderRawPhotoStatus(); else renderInfoPhotoStatus();
  } else {
    photoImageMode_ = false;
  }
}

void Ui::buildSettingsUi() {
  lv_obj_t* scr = lv_screen_active();
  settingsRoot_ = lv_obj_create(scr);
  lv_obj_remove_style_all(settingsRoot_);
  lv_obj_clear_flag(settingsRoot_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(settingsRoot_, 0, 0);
  lv_obj_set_size(settingsRoot_, 400, 300);
  lv_obj_set_style_bg_opa(settingsRoot_, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(settingsRoot_, 0, 0);
  lv_obj_set_style_pad_all(settingsRoot_, 0, 0);
  settingsTitle_ = makeLabel(settingsRoot_, "", titleFont(), 16, 10);
  settingsTag_ = makeLabel(settingsRoot_, "", smallFont(), 0, 11);
  lv_obj_align(settingsTag_, LV_ALIGN_TOP_RIGHT, -16, 11);
  makeRule(settingsRoot_, 14, 32, 372, 2);
  for(int i = 0; i < 7; ++i) {
    lv_obj_t* row = lv_obj_create(settingsRoot_);
    lv_obj_remove_style_all(row);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(row, 14, 39 + i * 28);
    lv_obj_set_size(row, 372, 26);
    lv_obj_set_style_bg_color(row, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(row, lv_color_black(), 0);
    lv_obj_set_style_border_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_radius(row, 4, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    settingsRow_[i] = row;
    settingsLabel_[i] = makeLabel(row, "", bodyFont(), 12, 4);
    settingsValue_[i] = makeLabel(row, "", bodyFont(), 0, 4);
    lv_obj_align(settingsValue_[i], LV_ALIGN_TOP_RIGHT, -12, 4);
  }
  settingsHelp_ = makeLabel(settingsRoot_, "", smallFont(), 16, 236);
  makeRule(settingsRoot_, 14, 266, 372, 1);
  settingsHintLeft_ = makeLabel(settingsRoot_, "", smallFont(), 16, 275);
  settingsHintRight_ = makeLabel(settingsRoot_, "", smallFont(), 0, 275);
  lv_obj_align(settingsHintRight_, LV_ALIGN_TOP_RIGHT, -16, 275);

  settingsConfirmBox_ = lv_obj_create(settingsRoot_);
  lv_obj_remove_style_all(settingsConfirmBox_);
  lv_obj_clear_flag(settingsConfirmBox_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(settingsConfirmBox_, 24, 70);
  lv_obj_set_size(settingsConfirmBox_, 352, 150);
  lv_obj_set_style_bg_color(settingsConfirmBox_, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(settingsConfirmBox_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(settingsConfirmBox_, lv_color_black(), 0);
  lv_obj_set_style_border_opa(settingsConfirmBox_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(settingsConfirmBox_, 2, 0);
  lv_obj_set_style_radius(settingsConfirmBox_, 4, 0);
  lv_obj_set_style_pad_all(settingsConfirmBox_, 0, 0);
  settingsConfirmTitle_ = makeLabel(settingsConfirmBox_, "", titleFont(), 16, 12);
  settingsConfirmLine1_ = makeLabel(settingsConfirmBox_, "", smallFont(), 16, 45);
  settingsConfirmLine2_ = makeLabel(settingsConfirmBox_, "", smallFont(), 16, 68);
  settingsConfirmHint_ = makeLabel(settingsConfirmBox_, "", smallFont(), 16, 112);
  lv_obj_add_flag(settingsConfirmBox_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(settingsRoot_, LV_OBJ_FLAG_HIDDEN);
}

void Ui::showSettings() {
  page_ = Page::Settings;
  settingsSel_ = 0; settingsConfirm_ = false; settingsNotice_[0] = '\0';
  if(settingsConfirmBox_) lv_obj_add_flag(settingsConfirmBox_, LV_OBJ_FLAG_HIDDEN);
  if(!settingsRoot_) return;
  const uint32_t n = lv_obj_get_child_count(lv_screen_active());
  for(uint32_t i = 0; i < n; ++i) {
    lv_obj_t* child = lv_obj_get_child(lv_screen_active(), i);
    if(child == settingsRoot_) lv_obj_clear_flag(child, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(child, LV_OBJ_FLAG_HIDDEN);
  }
}

void Ui::updateSettings(const AppModel& m) {
  const char* labelsZh[7] = {"界面动画", "语言", "时区", "轮询间隔", "清除凭据", "单色相框", "相册 UI"};
  const char* labelsEn[7] = {"Animations", "Language", "Time zone", "Poll interval", "Clear credentials", "Photo frame", "Photo UI"};
  const char* helpsZh[7] = {"短按 BOOT：开启 / 关闭", "短按 BOOT：中文 / English", "短按 BOOT +30 分 · 长按 BOOT -30 分", "短按 BOOT：5 / 10 / 15 / 30 / 60 分钟", "短按 BOOT 进入确认（清除凭据与余额缓存）", "短按 BOOT：进入单色相框主界面", "短按 BOOT：切换全屏相册 / 信息栏相册"};
  const char* helpsEn[7] = {"BOOT: toggle on / off", "BOOT: Chinese / English", "BOOT +30 min / hold BOOT -30 min", "BOOT: 5 / 10 / 15 / 30 / 60 min", "BOOT: ask before clearing credentials", "BOOT: open the monochrome photo frame", "BOOT: Full-screen / Info-bar album"};
  setTextIfChanged(settingsTitle_, lastSettingsTitle_, sizeof(lastSettingsTitle_), L("设置", "SETTINGS"));
  setTextIfChanged(settingsTag_, lastSettingsTag_, sizeof(lastSettingsTag_), L("偏好设置", "PREFERENCES"));
  for(int i = 0; i < 7; ++i) {
    const char* label = m.language == 1 ? labelsEn[i] : labelsZh[i];
    setTextIfChanged(settingsLabel_[i], lastSettingsLabel_[i], sizeof(lastSettingsLabel_[i]), label);
    char value[32] = "";
    switch(i) {
      case 0: snprintf(value, sizeof(value), "%s", m.animationsEnabled ? L("开启", "ON") : L("关闭", "OFF")); break;
      case 1: snprintf(value, sizeof(value), "%s", m.language == 0 ? "简体中文" : "English"); break;
      case 2: formatUtcOffset(m.tzOffsetMinutes, value, sizeof(value)); break;
      case 3: snprintf(value, sizeof(value), "%u %s", static_cast<unsigned>((m.pollSeconds + 59) / 60), L("分钟", "min")); break;
      case 4: snprintf(value, sizeof(value), "%s", L("按 BOOT", "Press BOOT")); break;
      case 5: snprintf(value, sizeof(value), "%s", L("进入", "Open")); break;
      case 6: snprintf(value, sizeof(value), "%s", m.photoUiMode ? L("信息栏相册", "Info-bar") : L("全屏相册", "Full-screen")); break;
    }
    setTextIfChanged(settingsValue_[i], lastSettingsValue_[i], sizeof(lastSettingsValue_[i]), value);
    if(settingsRow_[i]) lv_obj_set_style_border_width(settingsRow_[i], i == settingsSel_ ? 3 : 1, 0);
    if(i == settingsSel_ && settingsHelp_) {
      if(settingsNotice_[0]) setTextIfChanged(settingsHelp_, lastSettingsHelp_, sizeof(lastSettingsHelp_), settingsNotice_);
      else setTextIfChanged(settingsHelp_, lastSettingsHelp_, sizeof(lastSettingsHelp_), m.language == 1 ? helpsEn[i] : helpsZh[i]);
    }
  }
  setTextIfChanged(settingsHintLeft_, lastSettingsHintLeft_, sizeof(lastSettingsHintLeft_), L("KEY：选择   BOOT：调整", "KEY: SELECT   BOOT: CHANGE"));
  setTextIfChanged(settingsHintRight_, lastSettingsHintRight_, sizeof(lastSettingsHintRight_), L("长按 KEY：返回", "HOLD KEY: BACK"));
  setTextIfChanged(settingsConfirmTitle_, lastSettingsConfirmTitle_, sizeof(lastSettingsConfirmTitle_), L("确认清除全部凭据？", "CLEAR ALL CREDENTIALS?"));
  setTextIfChanged(settingsConfirmLine1_, lastSettingsConfirmLine1_, sizeof(lastSettingsConfirmLine1_), L("将清除 Wi-Fi、两路密钥与余额缓存。", "Removes Wi-Fi, both API keys, and balances in cache."));
  setTextIfChanged(settingsConfirmLine2_, lastSettingsConfirmLine2_, sizeof(lastSettingsConfirmLine2_), L("语言、时区、动画与轮询间隔会保留。", "Language, time zone, animations and poll interval remain."));
  setTextIfChanged(settingsConfirmHint_, lastSettingsConfirmHint_, sizeof(lastSettingsConfirmHint_), L("BOOT：确认清除     KEY：取消", "BOOT: CONFIRM      KEY: CANCEL"));
}

void Ui::finishEntrance() {
  entrancePending_ = false; entranceRunning_ = false;
  for(int i = 0; i < 2; ++i) {
    if(card_[i]) lv_obj_set_y(card_[i], 138);
    if(rules_[i]) lv_obj_set_width(rules_[i], 372);
  }
}

SettingsAction Ui::takeSettingsAction() {
  const SettingsAction a = settingsAction_; settingsAction_ = SettingsAction::None; return a;
}

bool Ui::takeClearCredentialsRequest() {
  const bool v = clearCredentialsRequest_; clearCredentialsRequest_ = false; return v;
}

void Ui::setDetailNotice(const char* text, uint32_t durationMs) {
  strncpy(detailNotice_, text ? text : "", sizeof(detailNotice_) - 1);
  detailNotice_[sizeof(detailNotice_) - 1] = '\0';
  detailNoticeUntilMs_ = durationMs ? millis() + durationMs : 0;
  if(detailNoticeLabel_) setTextIfChanged(detailNoticeLabel_, lastDetailNotice_, sizeof(lastDetailNotice_), detailNotice_);
}

void Ui::updateDetail(const AppModel& m) {
  const int slot = detailView_ == 1 ? 1 : 0;
  const bool xixi = m.slots[slot].provider == kProviderXixiapi;
  const BalanceModel& b = slot == 1 ? m.xixiapi : m.deepseek;
  char fallbackTitle[32]; snprintf(fallbackTitle, sizeof(fallbackTitle), "%s", m.slots[slot].provider == kProviderNone ? L("未分配账号", "NO ACCOUNT") : (xixi ? L("xixiapi 账户", "XIXIAPI ACCOUNT") : L("DeepSeek 官方", "DEEPSEEK OFFICIAL")));
  setTextIfChanged(detailTitle_, lastDetailTitle_, sizeof(lastDetailTitle_), m.slots[slot].alias[0] ? m.slots[slot].alias : fallbackTitle);
  setTextIfChanged(detailTag_, lastDetailTag_, sizeof(lastDetailTag_), slot == 1 ? L("余额 02", "BALANCE 02") : L("余额 01", "BALANCE 01"));
  setTextIfChanged(detailCaption_, lastDetailCaption_, sizeof(lastDetailCaption_), xixi ? L("钱包余额", "WALLET BALANCE") : L("官方余额", "OFFICIAL BALANCE"));
  setTextIfChanged(detailSource_, lastDetailSource_, sizeof(lastDetailSource_), m.slots[slot].provider == kProviderNone ? L("来源 --", "SOURCE --") : (xixi ? L("来源 xixiapi.io/v1/usage", "SOURCE xixiapi.io/v1/usage") : L("来源 api.deepseek.com/user/balance", "SOURCE api.deepseek.com/user/balance")));
  setTextIfChanged(detailHintLeft_, lastDetailHintLeft_, sizeof(lastDetailHintLeft_), L("KEY：返回   BOOT：刷新", "KEY: BACK   BOOT: REFRESH"));
  setTextIfChanged(detailHintRight_, lastDetailHintRight_, sizeof(lastDetailHintRight_), L("长按 BOOT：全部刷新", "HOLD BOOT: REFRESH ALL"));

  const bool hasValue = b.state != ProviderState::NotConfigured && b.amount[0];
  char padded[14];
  const bool numeric = hasValue && padDetailAmount(b.amount, padded);
  if(detailAmountSeg_) {
    if(numeric) {
      detailAmountSeg_->setVisible(true);
      if(strncmp(lastDetailAmount_, padded, sizeof(lastDetailAmount_) - 1) != 0) {
        strncpy(lastDetailAmount_, padded, sizeof(lastDetailAmount_) - 1); lastDetailAmount_[sizeof(lastDetailAmount_) - 1] = '\0';
        detailAmountSeg_->set(padded);
      }
    } else {
      detailAmountSeg_->setVisible(false);
      lastDetailAmount_[0] = '\0';
    }
  }
  const char* noValue = hasValue ? b.amount : (b.state == ProviderState::Fetching ? L("获取中...", "CHECKING...") : L("暂无数据", "NO VALUE YET"));
  if(detailNoValue_) {
    if(numeric) lv_obj_add_flag(detailNoValue_, LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(detailNoValue_, LV_OBJ_FLAG_HIDDEN);
    setTextIfChanged(detailNoValue_, lastDetailNoValue_, sizeof(lastDetailNoValue_), noValue);
  }
  char cur[16] = "";
  if((numeric || (hasValue && strcmp(b.amount, "UNLIMITED") == 0)) && b.currency[0]) currencyLabel(b.currency, m.language, cur, sizeof(cur));
  if(detailCurrency_) {
    if(numeric) lv_obj_clear_flag(detailCurrency_, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(detailCurrency_, LV_OBJ_FLAG_HIDDEN);
    setTextIfChanged(detailCurrency_, lastDetailCurrency_, sizeof(lastDetailCurrency_), cur);
  }

  const char* state = L("等待中", "WAITING");
  char note[84];
  snprintf(note, sizeof(note), L("每 %u 分钟自动刷新", "AUTO REFRESH EVERY %u MIN"), static_cast<unsigned>((m.pollSeconds + 59) / 60));
  switch(b.state) {
    case ProviderState::Idle: state = L("等待中", "WAITING"); break;
    case ProviderState::Fetching: state = L("获取中...", "CHECKING..."); snprintf(note, sizeof(note), "%s", L("正在连接数据源", "CONTACTING PROVIDER")); break;
    case ProviderState::Fresh:
      if(!b.usable) { state = L("账户不可用", "ACCOUNT UNAVAILABLE"); snprintf(note, sizeof(note), "%s", L("数据源报告账户不可用", "PROVIDER REPORTS ACCOUNT UNAVAILABLE")); }
      else { state = L("可用", "AVAILABLE"); snprintf(note, sizeof(note), "%s", xixi ? L("钱包剩余可用余额", "REMAINING WALLET BALANCE") : L("官方账户可用总余额", "TOTAL BALANCE CAN BE USED")); }
      break;
    case ProviderState::Stale:
      if(!b.usable) { state = L("缓存 · 不可用", "CACHED / UNAVAILABLE"); snprintf(note, sizeof(note), "%s", L("旧值，请勿作为可用额度", "OLD VALUE - DO NOT USE")); }
      else { state = L("缓存 · 最后成功值", "CACHED / LAST GOOD"); snprintf(note, sizeof(note), "%s", L("当前为缓存值，非实时余额", "STALE VALUE - NOT A LIVE FETCH")); }
      break;
    case ProviderState::AuthError: state = L("鉴权失败", "AUTH ERROR"); snprintf(note, sizeof(note), "%s", L("自动轮询已暂停，请检查凭据", "AUTO POLL PAUSED - CHECK KEY")); break;
    case ProviderState::ProtocolError: state = L("数据异常", "BAD RESPONSE"); snprintf(note, sizeof(note), "%s", L("响应格式异常，已保留旧值", "LAST GOOD VALUE KEPT ON ERROR")); break;
    case ProviderState::NetworkError: state = L("离线", "OFFLINE"); snprintf(note, sizeof(note), "%s", L("网络失败，已保留最后成功值", "LAST GOOD VALUE KEPT ON ERROR")); break;
    default: state = L("未配置", "NOT CONFIGURED"); snprintf(note, sizeof(note), "%s", L("请通过 USB 配置台写入凭据", "CONFIGURE THIS SOURCE VIA USB CONSOLE")); break;
  }
  setTextIfChanged(detailState_, lastDetailState_, sizeof(lastDetailState_), state);
  char last[40];
  if(b.fetchedAt != 0) {
    char hm[8]; formatHHMMAtTz(b.fetchedAt, m.tzOffsetMinutes, hm, sizeof(hm));
    snprintf(last, sizeof(last), "%s %s", L("最后成功", "LAST GOOD"), hm);
  } else snprintf(last, sizeof(last), "%s", L("尚无成功记录", "NO SUCCESSFUL UPDATE"));
  setTextIfChanged(detailLast_, lastDetailLast_, sizeof(lastDetailLast_), last);
  setTextIfChanged(detailNote_, lastDetailNote_, sizeof(lastDetailNote_), note);
  const SlotGuardModel& gm = m.guardSlot[slot];
  char gsum[56]; formatGuardSummary(gm, gsum, sizeof(gsum));
  char gtrend[96]; formatGuardTrend(gm, gtrend, sizeof(gtrend));
  char gline[160];
  if(gm.activeMask && gsum[0] && gtrend[0]) snprintf(gline, sizeof(gline), "%s · %s", gsum, gtrend);
  else if(gm.activeMask) snprintf(gline, sizeof(gline), "%s", gsum);
  else snprintf(gline, sizeof(gline), "%s", gtrend);
  setTextIfChanged(detailGuard_, lastDetailGuard_, sizeof(lastDetailGuard_), gline);
  setTextIfChanged(detailNoticeLabel_, lastDetailNotice_, sizeof(lastDetailNotice_), detailNotice_);
}
void Ui::updateEnvironment(const AppModel& m) {
  auto fmtDeci = [](char* out, size_t cap, int16_t deci) {
    const int a = deci < 0 ? -static_cast<int>(deci) : static_cast<int>(deci);
    snprintf(out, cap, "%s%d.%d", deci < 0 ? "-" : "", a / 10, a % 10);
  };
  // Current values: large 7-seg clock, temperature and humidity.
  setTextIfChanged(envTitle_, lastEnvTitle_, sizeof(lastEnvTitle_), L("温湿度历史", "ENV HISTORY"));
  setTextIfChanged(envHintLeft_, lastEnvHintLeft_, sizeof(lastEnvHintLeft_), L("KEY：返回   BOOT：范围", "KEY: BACK   BOOT: RANGE"));
  setTextIfChanged(envHintRight_, lastEnvHintRight_, sizeof(lastEnvHintRight_), L("长按 BOOT：翻页", "HOLD BOOT: PAGE"));
  setTextIfChanged(envTempCaption_, lastEnvTempCaption_, sizeof(lastEnvTempCaption_), L("温度 ℃", "TEMP C"));
  setTextIfChanged(envHumCaption_, lastEnvHumCaption_, sizeof(lastEnvHumCaption_), L("湿度 %", "RH %"));
  if(m.timeValid) {
    char d[32]; static const char* kZh[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    const int wd = (m.weekday >= 0 && m.weekday < 7) ? m.weekday : 0;
    snprintf(d, sizeof(d), "%04d-%02d-%02d  %s", m.year, m.month, m.day, language_ == 1 ? "" : kZh[wd]);
    setTextIfChanged(envDate_, lastEnvDate_, sizeof(lastEnvDate_), d);
    char c[16]; snprintf(c, sizeof(c), "%02d:%02d:%02d", m.hour, m.minute, m.second);
    if(envClockSeg_) envClockSeg_->set(c);
  } else {
    setTextIfChanged(envDate_, lastEnvDate_, sizeof(lastEnvDate_), L("时钟 --", "RTC --"));
    if(envClockSeg_) envClockSeg_->set("        ");
  }
  if(m.envValid) {
    int td = static_cast<int>(lroundf(m.tempC * 10.0f)); int hd = static_cast<int>(lroundf(m.humidity * 10.0f));
    char ts[6] = " --.-", hs[6] = " --.-";
    const int ta = td < 0 ? -td : td; const bool tok = ta / 10 <= 99;
    if(tok) { ts[0] = td < 0 ? '-' : ' '; ts[1] = (ta / 10) >= 10 ? static_cast<char>('0' + (ta / 10) / 10) : ' '; ts[2] = static_cast<char>('0' + (ta / 10) % 10); ts[3] = '.'; ts[4] = static_cast<char>('0' + ta % 10); }
    const bool hok = hd >= 0 && hd / 10 <= 999;
    if(hok) { hs[0] = (hd / 10) >= 100 ? static_cast<char>('0' + (hd / 10) / 100) : ' '; hs[1] = (hd / 10) >= 10 ? static_cast<char>('0' + ((hd / 10) / 10) % 10) : ' '; hs[2] = static_cast<char>('0' + (hd / 10) % 10); hs[3] = '.'; hs[4] = static_cast<char>('0' + hd % 10); }
    if(envTempSeg_) envTempSeg_->set(ts);
    if(envHumSeg_) envHumSeg_->set(hs);
  } else {
    if(envTempSeg_) envTempSeg_->set(" --.-");
    if(envHumSeg_) envHumSeg_->set(" --.-");
  }

  if(!m.envHistory) return;
  const EnvHistoryModel& h = *m.envHistory;
  if(h.count > kEnvHistoryMax) return; // defensive: model is owned by this firmware
  const uint32_t firstAll = h.count ? h.at(0).epoch : 0;
  const uint32_t lastAll = h.count ? h.at(h.count - 1).epoch : 0;
  bool dirty = envDirty_ || envSeenCount_ != h.count || envSeenFirst_ != firstAll || envSeenLast_ != lastAll ||
               envSeenRange_ != envRangeIdx_ || envSeenLang_ != language_ || envSeenPage_ != envLogPage_;
  if(!dirty) return;
  envDirty_ = false;
  static const uint32_t kRangeSec[3] = {3600u, 21600u, 43200u};
  static const char* kRangeZh[3] = {"1小时", "6小时", "12小时"};
  static const char* kRangeEn[3] = {"1 HOUR", "6 HOURS", "12 HOURS"};
  if(envRangeIdx_ < 0 || envRangeIdx_ > 2) envRangeIdx_ = 0;
  const uint32_t rangeSec = kRangeSec[envRangeIdx_];
  const uint32_t cutoff = lastAll > rangeSec ? lastAll - rangeSec : 0;
  int first = 0; while(first < h.count && h.at(first).epoch < cutoff) ++first;
  const int n = h.count - first;
  char tag[48]; snprintf(tag, sizeof(tag), "TF · %s", language_ == 1 ? kRangeEn[envRangeIdx_] : kRangeZh[envRangeIdx_]);
  setTextIfChanged(envTag_, lastEnvTag_, sizeof(lastEnvTag_), tag);

  auto renderPlot = [&](lv_obj_t* plot, lv_obj_t* line, lv_point_precise_t* pts, bool temp, lv_obj_t* info, char* lastInfo, size_t infoCap) {
    if(n <= 0) {
      if(line) { lv_obj_add_flag(line, LV_OBJ_FLAG_HIDDEN); if(plot) lv_obj_invalidate(plot); }
      setTextIfChanged(info, lastInfo, infoCap, temp ? L("温度 ℃  --", "TEMP C  --") : L("湿度 %  --", "RH %  --"));
      return;
    }
    int16_t vmin = INT16_MAX, vmax = INT16_MIN;
    for(int i = first; i < h.count; ++i) { const int16_t v = temp ? h.at(i).tempDeci : static_cast<int16_t>(h.at(i).rhDeci); if(v < vmin) vmin = v; if(v > vmax) vmax = v; }
    int lo = vmin, hi = vmax;
    if(hi - lo < (temp ? 4 : 10)) { const int mid = (hi + lo) / 2; const int half = temp ? 2 : 5; lo = mid - half; hi = mid + half; }
    const int points = n < kEnvPlotMax ? n : kEnvPlotMax;
    for(int j = 0; j < points; ++j) {
      const int a = first + (j * n) / points;
      const int b = first + ((j + 1) * n) / points;
      if(b <= a) continue;
      int32_t sum = 0; for(int i = a; i < b; ++i) sum += temp ? h.at(i).tempDeci : static_cast<int16_t>(h.at(i).rhDeci);
      const int avg = sum / (b - a);
      int32_t x = points == 1 ? 152 : 2 + static_cast<int32_t>((static_cast<int64_t>(j) * 299) / (points - 1));
      int32_t y = 2 + static_cast<int32_t>((static_cast<int64_t>(hi - avg) * 31) / (hi - lo));
      if(y < 2) y = 2; if(y > 33) y = 33;
      pts[j].x = x; pts[j].y = y;
    }
    if(line) {
      lv_obj_clear_flag(line, LV_OBJ_FLAG_HIDDEN);
      lv_line_set_points_mutable(line, pts, static_cast<uint32_t>(points));
      if(plot) lv_obj_invalidate(plot);
    }
    char range[32], low[16], high[16]; fmtDeci(low, sizeof(low), static_cast<int16_t>(vmin)); fmtDeci(high, sizeof(high), static_cast<int16_t>(vmax));
    snprintf(range, sizeof(range), "%s - %s", low, high);
    char lineInfo[56];
    if(temp) snprintf(lineInfo, sizeof(lineInfo), L("温度 ℃  %s", "TEMP C  %s"), range);
    else snprintf(lineInfo, sizeof(lineInfo), L("湿度 %%  %s", "RH %%  %s"), range);
    setTextIfChanged(info, lastInfo, infoCap, lineInfo);
  };
  renderPlot(envTempPlot_, envTempLine_, envTempPts_, true, envTempInfo_, lastEnvTempInfo_, sizeof(lastEnvTempInfo_));
  renderPlot(envHumPlot_, envHumLine_, envHumPts_, false, envHumInfo_, lastEnvHumInfo_, sizeof(lastEnvHumInfo_));

  if(n > 0) {
    char a[8], b[8]; formatHHMMAtTz(h.at(first).epoch, m.tzOffsetMinutes, a, sizeof(a)); formatHHMMAtTz(h.at(h.count - 1).epoch, m.tzOffsetMinutes, b, sizeof(b));
    setTextIfChanged(envAxisStart_, lastEnvAxisStart_, sizeof(lastEnvAxisStart_), a);
    setTextIfChanged(envAxisEnd_, lastEnvAxisEnd_, sizeof(lastEnvAxisEnd_), b);
  } else {
    setTextIfChanged(envAxisStart_, lastEnvAxisStart_, sizeof(lastEnvAxisStart_), "");
    setTextIfChanged(envAxisEnd_, lastEnvAxisEnd_, sizeof(lastEnvAxisEnd_), "");
  }

  const int pages = n <= 0 ? 1 : (n + 2) / 3;
  if(envLogPage_ >= pages) envLogPage_ = 0;
  if(n <= 0) {
    setTextIfChanged(envLogTitle_, lastEnvLogTitle_, sizeof(lastEnvLogTitle_), L("采样日志 · 暂无记录", "SAMPLE LOG - NO RECORDS"));
    for(int r = 0; r < 3; ++r) setTextIfChanged(envLogRow_[r], lastEnvLogRow_[r], sizeof(lastEnvLogRow_[r]), "");
  } else {
    char title[64];
    if(language_ == 1) snprintf(title, sizeof(title), "SAMPLE LOG %u/%u  ·  every 30 s", static_cast<unsigned>(envLogPage_ + 1), static_cast<unsigned>(pages));
    else snprintf(title, sizeof(title), "采样日志 %u/%u 页  ·  每30秒", static_cast<unsigned>(envLogPage_ + 1), static_cast<unsigned>(pages));
    setTextIfChanged(envLogTitle_, lastEnvLogTitle_, sizeof(lastEnvLogTitle_), title);
    for(int r = 0; r < 3; ++r) {
      const int off = static_cast<int>(envLogPage_) * 3 + r; char row[56] = "";
      if(off < n) {
        const EnvSample& s = h.at(h.count - 1 - off);
        const time_t local = static_cast<time_t>(s.epoch) + static_cast<int32_t>(m.tzOffsetMinutes) * 60; struct tm tm{}; gmtime_r(&local, &tm);
        char tbuf[16], tb[16], hb[16]; strftime(tbuf, sizeof(tbuf), "%H:%M:%S", &tm); fmtDeci(tb, sizeof(tb), s.tempDeci); fmtDeci(hb, sizeof(hb), static_cast<int16_t>(s.rhDeci));
        if(language_ == 1) snprintf(row, sizeof(row), "%s   %s C   %s %%", tbuf, tb, hb);
        else snprintf(row, sizeof(row), "%s   %s℃   %s%%", tbuf, tb, hb);
      }
      setTextIfChanged(envLogRow_[r], lastEnvLogRow_[r], sizeof(lastEnvLogRow_[r]), row);
    }
  }
  envSeenCount_ = h.count; envSeenFirst_ = firstAll; envSeenLast_ = lastAll; envSeenRange_ = static_cast<uint8_t>(envRangeIdx_); envSeenLang_ = language_; envSeenPage_ = envLogPage_;
}

void Ui::updateFocusStyle() {
  for(int i = 0; i < 2; ++i) {
    if(card_[i]) lv_obj_set_style_border_width(card_[i], i == focus_ ? 3 : 1, 0);
  }
  if(envFocusBox_) {
    if(focus_ == 2) lv_obj_clear_flag(envFocusBox_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(envFocusBox_, LV_OBJ_FLAG_HIDDEN);
  }
  if(hintLabel_ && !hintIsTransient_ && otaStage_ == OtaStage::Idle) {
    char h[64]; const char* nm = focus_ == 2 ? L("温湿度", "ENV") : (focus_ < 2 && lastBalanceTitle_[focus_][0] ? lastBalanceTitle_[focus_] : "DeepSeek");
    snprintf(h, sizeof(h), "%s%s", L("焦点：", "FOCUS: "), nm);
    lv_label_set_text(hintLabel_, h);
  }
}

void Ui::setTextIfChanged(lv_obj_t* label, char* last, size_t cap, const char* value) {
  if(!label || strncmp(last, value, cap - 1) == 0) return;
  strncpy(last, value, cap - 1); last[cap - 1] = '\0';
  lv_label_set_text(label, value);
}

const char* Ui::stateText(ProviderState s) const {
  switch(s) {
    case ProviderState::Idle: return L("等待中", "IDLE");
    case ProviderState::Fetching: return L("更新中", "UPDATING");
    case ProviderState::Fresh: return L("已更新", "UPDATED");
    case ProviderState::Stale: return L("缓存", "CACHE");
    case ProviderState::AuthError: return L("鉴权失败", "AUTH ERROR");
    case ProviderState::ProtocolError: return L("数据异常", "BAD RESPONSE");
    case ProviderState::NetworkError: return L("离线", "OFFLINE");
    default: return L("未配置", "NOT CONFIGURED");
  }
}

void Ui::slotTitle(uint8_t provider, const char* alias, char* out, size_t cap) const {
  if(!out || cap == 0) return;
  if(alias && alias[0]) snprintf(out, cap, "%s", alias);
  else if(provider == kProviderDeepSeek) snprintf(out, cap, "DeepSeek");
  else if(provider == kProviderXixiapi) snprintf(out, cap, "xixiapi");
  else snprintf(out, cap, "%s", L("未分配账号", "NO ACCOUNT"));
}

namespace {
void formatGuardDays(uint32_t milli, bool infinite, char* out, size_t cap) {
  if(infinite || milli == 0) { snprintf(out, cap, "--"); return; }
  if(milli < 1000) { snprintf(out, cap, "<1"); return; }
  if(milli < 10000) { const uint32_t tenths = (milli + 50u) / 100u; snprintf(out, cap, "%u.%u", static_cast<unsigned>(tenths / 10u), static_cast<unsigned>(tenths % 10u)); return; }
  if(milli < 99000) { uint32_t d = (milli + 500u) / 1000u; if(d > 99u) d = 99u; snprintf(out, cap, "%u", static_cast<unsigned>(d)); return; }
  snprintf(out, cap, "99+");
}
} // namespace

void Ui::formatGuardSummary(const SlotGuardModel& g, char* out, size_t cap) const {
  if(!out || cap == 0) return; out[0] = '\0';
  const uint8_t m = g.activeMask;
  if(m & guardlogic::bitFor(guardlogic::Auth)) { snprintf(out, cap, "%s", L("! 鉴权失败", "! AUTH ERROR")); return; }
  if(m & guardlogic::bitFor(guardlogic::Unavailable)) { snprintf(out, cap, "%s", L("! 账户不可用", "! UNAVAILABLE")); return; }
  if(m & guardlogic::bitFor(guardlogic::LowBalance)) { snprintf(out, cap, "%s", L("! 余额偏低", "! LOW BALANCE")); return; }
  if(m & guardlogic::bitFor(guardlogic::LowRunway)) {
    if(g.trendValid && !g.trendInfinite && g.daysLeftMilli > 0) {
      char days[12]; formatGuardDays(g.daysLeftMilli, false, days, sizeof(days));
      if(language_ == 1) snprintf(out, cap, "! ~%s DAYS LEFT", days); else snprintf(out, cap, "! 约 %s 天可用", days);
    } else snprintf(out, cap, "%s", L("! 可用不足", "! LOW RUNWAY"));
    return;
  }
  if(m & guardlogic::bitFor(guardlogic::Stale)) { snprintf(out, cap, "%s", L("! 数据过期", "! DATA STALE")); return; }
}

void Ui::formatGuardTrend(const SlotGuardModel& g, char* out, size_t cap) const {
  if(!out || cap == 0) return; out[0] = '\0';
  if(!g.trendValid) {
    if(g.trendReason == guardlogic::TimeInvalid) snprintf(out, cap, "%s", L("时钟无效，暂无趋势", "TREND -- RTC INVALID"));
    else snprintf(out, cap, "%s", L("趋势数据不足", "TREND: NOT ENOUGH DATA"));
    return;
  }
  char amount[24]; moneyutil::format(g.dailyBurnMicros, amount, sizeof(amount));
  char cur[16]; currencyLabel(g.trendCurrency, language_, cur, sizeof(cur));
  if(g.trendInfinite) { snprintf(out, cap, "%s %s %s · %s", L("估算日耗", "EST. BURN"), amount, cur, L("暂无消耗", "NO SPEND")); return; }
  char days[12]; formatGuardDays(g.daysLeftMilli, g.trendInfinite, days, sizeof(days));
  if(language_ == 1) snprintf(out, cap, "EST. BURN %s %s · ~%s DAYS LEFT", amount, cur, days);
  else snprintf(out, cap, "估算日耗 %s %s · 可用约 %s 天", amount, cur, days);
}

void Ui::updateBalanceCard(int index, const BalanceModel& b, uint8_t provider, const char* alias, int16_t tzMinutes, const SlotGuardModel& guard) {
  char baseTitle[32]; slotTitle(provider, alias, baseTitle, sizeof(baseTitle));
  char titleText[40];
  if(guard.activeMask) snprintf(titleText, sizeof(titleText), "! %s", baseTitle); else snprintf(titleText, sizeof(titleText), "%s", baseTitle);
  if(strncmp(lastBalanceTitle_[index], titleText, sizeof(lastBalanceTitle_[index]) - 1) != 0) {
    strncpy(lastBalanceTitle_[index], titleText, sizeof(lastBalanceTitle_[index]) - 1); lastBalanceTitle_[index][sizeof(lastBalanceTitle_[index]) - 1] = '\0';
    lv_label_set_text(balanceTitle_[index], titleText);
    cardTitleChanged_ = true;
  }
  const bool hasAmount = b.state != ProviderState::NotConfigured && b.amount[0];
  char cur[16] = "";
  if(hasAmount && b.currency[0]) currencyLabel(b.currency, language_, cur, sizeof(cur));
  setTextIfChanged(balanceCurrency_[index], lastCurrency_[index], sizeof(lastCurrency_[index]), cur);

  // xixiapi/中转站 dashboard value is rounded to cents so the much wider bold glyphs fit.
  // The raw six-decimal value remains intact in BalanceModel, detail page and TF logs.
  char rounded[16] = ""; const char* displayAmount = b.amount;
  if(provider == kProviderXixiapi && hasAmount && formatCentsForDisplay(b.amount, rounded, sizeof(rounded))) displayAmount = rounded;
  char segText[16] = "";
  const bool numeric = hasAmount && compactSegAmount(displayAmount, segText);
  if(numeric) {
    balanceSeg_[index]->setVisible(true);
    if(strncmp(lastSegAmount_[index], segText, sizeof(lastSegAmount_[index]) - 1) != 0) {
      strncpy(lastSegAmount_[index], segText, sizeof(lastSegAmount_[index]) - 1); lastSegAmount_[index][sizeof(lastSegAmount_[index]) - 1] = '\0';
      balanceSeg_[index]->set(segText);
    }
    lv_obj_add_flag(balanceValue_[index], LV_OBJ_FLAG_HIDDEN);
    lastVal_[index][0] = '\0';
  } else {
    balanceSeg_[index]->setVisible(false);
    lastSegAmount_[index][0] = '\0';
    lv_obj_clear_flag(balanceValue_[index], LV_OBJ_FLAG_HIDDEN);
    char val[32];
    if(hasAmount) snprintf(val, sizeof(val), "%s", displayAmount);
    else if(b.state == ProviderState::Fetching) snprintf(val, sizeof(val), "...");
    else snprintf(val, sizeof(val), "--");
    if(strncmp(lastVal_[index], val, sizeof(lastVal_[index]) - 1) != 0) {
      strncpy(lastVal_[index], val, sizeof(lastVal_[index]) - 1); lastVal_[index][sizeof(lastVal_[index]) - 1] = '\0';
      lv_label_set_text(balanceValue_[index], val);
    }
  }

  char hm[8]; formatHHMMAtTz(b.fetchedAt, tzMinutes, hm, sizeof(hm));
  char f[56];
  const bool hasTime = b.fetchedAt != 0;
  if(guard.activeMask) formatGuardSummary(guard, f, sizeof(f));
  else if(b.state == ProviderState::NotConfigured) snprintf(f, sizeof(f), "%s", L("未配置", "NOT CONFIGURED"));
  else if(!b.usable && (b.state == ProviderState::Fresh || b.state == ProviderState::Stale)) {
    if(hasTime) snprintf(f, sizeof(f), "%s%s%s", b.state == ProviderState::Stale ? L("缓存·不可用 ", "CACHE / UNAVAILABLE ") : L("不可用 ", "UNAVAILABLE "), L("", ""), hm);
    else snprintf(f, sizeof(f), "%s", L("不可用", "UNAVAILABLE"));
  } else if(b.state == ProviderState::Fresh || b.state == ProviderState::Stale) {
    if(hasTime) snprintf(f, sizeof(f), "%s %s", stateText(b.state), hm);
    else snprintf(f, sizeof(f), "%s", stateText(b.state));
  } else snprintf(f, sizeof(f), "%s", stateText(b.state));
  setTextIfChanged(balanceFooter_[index], lastFooter_[index], sizeof(lastFooter_[index]), f);
}

void Ui::update(const AppModel& m) {
  const bool languageChanged = language_ != m.language;
  const uint8_t newPhotoUiMode = m.photoUiMode ? 1 : 0;
  const bool photoUiChanged = photoUiMode_ != newPhotoUiMode;
  language_ = m.language; animationsEnabled_ = m.animationsEnabled; tzOffsetMinutes_ = m.tzOffsetMinutes; pollSeconds_ = m.pollSeconds; otaStage_ = m.otaStage;
  photoUiMode_ = newPhotoUiMode;
  photoClockValid_ = m.timeValid; photoYear_ = static_cast<int16_t>(m.year); photoMonth_ = static_cast<uint8_t>(m.month);
  photoDay_ = static_cast<uint8_t>(m.day); photoWeekday_ = static_cast<int8_t>(m.weekday);
  photoHour_ = static_cast<uint8_t>(m.hour); photoMinute_ = static_cast<uint8_t>(m.minute); photoSecond_ = static_cast<uint8_t>(m.second);
  photoEnvValid_ = m.envValid; photoTempC_ = m.tempC; photoHumidity_ = m.humidity;
  photoBatteryValid_ = m.batteryValid; photoBatteryPercent_ = m.batteryPercent;
  photoWifiConfigured_ = m.wifiConfigured; photoWifiLastRssi_ = m.wifiRssiLast;
  if(!animationsEnabled_ && (entrancePending_ || entranceRunning_)) finishEntrance();
  if(page_ == Page::Photo) {
    // Info-bar mode needs LVGL ticking (photoImageMode_ remains false there). A config/language
    // change while the photo page is open reuses the last frame/status without reloading from SD.
    if(photoUiChanged) applyPhotoContent();
    if(photoUiMode_ == 1) {
      updatePhotoInfo();
      if(languageChanged && photoContent_ == PhotoContent::Status) renderInfoPhotoStatus();
    } else if(languageChanged && photoContent_ == PhotoContent::Status) {
      renderRawPhotoStatus();
    }
    return;
  }
  if(page_ == Page::Detail) { updateDetail(m); return; }
  if(page_ == Page::Environment) { updateEnvironment(m); return; }
  if(page_ == Page::Settings) { updateSettings(m); return; }
  if(languageChanged) updateFocusStyle();
  if(m.otaStage != OtaStage::Idle) {
    char msg[48];
    switch(m.otaStage) {
      case OtaStage::Preparing: snprintf(msg, sizeof(msg), "%s", L("正在准备更新", "OTA PREPARING")); break;
      case OtaStage::Downloading: snprintf(msg, sizeof(msg), L("更新中 %u%%", "OTA %u%%"), static_cast<unsigned>(m.otaPercent)); break;
      case OtaStage::Verifying: snprintf(msg, sizeof(msg), "%s", L("正在校验更新", "OTA VERIFYING")); break;
      case OtaStage::Rebooting: snprintf(msg, sizeof(msg), "%s", L("更新成功，正在重启", "OTA OK - REBOOTING")); break;
      case OtaStage::Failed: snprintf(msg, sizeof(msg), "%s", L("更新失败", "OTA FAILED")); break;
      default: msg[0] = '\0'; break;
    }
    if(msg[0] && strncmp(lastOtaHint_, msg, sizeof(lastOtaHint_) - 1) != 0) {
      strncpy(lastOtaHint_, msg, sizeof(lastOtaHint_) - 1); lastOtaHint_[sizeof(lastOtaHint_) - 1] = '\0';
      hintIsTransient_ = false; hintUntilMs_ = 0;
      if(hintLabel_) lv_label_set_text(hintLabel_, msg);
    }
  } else if(lastOtaHint_[0]) {
    lastOtaHint_[0] = '\0';
    updateFocusStyle();
  }

  setTextIfChanged(brandLabel_, lastBrand_, sizeof(lastBrand_), L("AI 额度", "AI QUOTA"));
  setTextIfChanged(hint2Label_, lastHint2_, sizeof(lastHint2_), focus_ == 2 ? L("KEY 切换 / BOOT 历史", "KEY NEXT  /  BOOT HISTORY") : L("KEY 切换 / BOOT 详情", "KEY NEXT  /  BOOT DETAIL"));
  // Clock and date.
  if(m.timeValid) {
    const bool changed = !lastTimeValid_ || m.hour != lastHour_ || m.minute != lastMinute_ || m.second != lastSecond_;
    if(changed) {
      char t[16];
      snprintf(t, sizeof(t), "%02d:%02d:%02d", m.hour, m.minute, m.second);
      if(time_) time_->set(t);
      lastHour_ = m.hour; lastMinute_ = m.minute; lastSecond_ = m.second;
      lastTimeValid_ = true;
    }
    char d[24]; snprintf(d, sizeof(d), "%04d-%02d-%02d", m.year, m.month, m.day);
    setTextIfChanged(dateLabel_, lastDate_, sizeof(lastDate_), d);
    static const char* kWdZh[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    static const char* kWdEn[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    const int wd = (m.weekday >= 0 && m.weekday < 7) ? m.weekday : 0;
    setTextIfChanged(weekLabel_, lastWeek_, sizeof(lastWeek_), language_ == 1 ? kWdEn[wd] : kWdZh[wd]);
  } else {
    if(!lastTimeValid_) { if(time_) time_->set("--:--:--"); }
    lastTimeValid_ = false;
    setTextIfChanged(dateLabel_, lastDate_, sizeof(lastDate_), "---- -- --");
    setTextIfChanged(weekLabel_, lastWeek_, sizeof(lastWeek_), L("时钟 --", "RTC --"));
  }

  // Environment.
  if(m.envValid) {
    char t[32], h[24];
    if(language_ == 1) {
      snprintf(t, sizeof(t), "T %4.1f C", m.tempC);
      snprintf(h, sizeof(h), "RH %2.0f %%", m.humidity);
    } else {
      snprintf(t, sizeof(t), "温度 %4.1f℃", m.tempC);
      snprintf(h, sizeof(h), "湿度 %2.0f%%", m.humidity);
    }
    setTextIfChanged(tempLabel_, lastTemp_, sizeof(lastTemp_), t);
    setTextIfChanged(humLabel_, lastHum_, sizeof(lastHum_), h);
  } else {
    setTextIfChanged(tempLabel_, lastTemp_, sizeof(lastTemp_), L("温度 --.-℃", "T --.- C"));
    setTextIfChanged(humLabel_, lastHum_, sizeof(lastHum_), L("湿度 --%", "RH -- %"));
  }

  // Link and battery summary.
  char top[64];
  const char* link;
  if(language_ == 1) link = !m.wifiConfigured ? "WIFI OFF" : (m.wifiConnected ? "WIFI ONLINE" : "WIFI READY");
  else link = !m.wifiConfigured ? "网络未配置" : (m.wifiConnected ? "网络已连接" : "网络待机");
  if(m.batteryValid) snprintf(top, sizeof(top), language_ == 1 ? "%s  BAT ~%d%%" : "%s  电量 %d%%", link, m.batteryPercent);
  else snprintf(top, sizeof(top), language_ == 1 ? "%s  BAT --%%" : "%s  电量 --%%", link);
  setTextIfChanged(wifiLabel_, lastWifi_, sizeof(lastWifi_), top);

  cardTitleChanged_ = false;
  updateBalanceCard(0, m.deepseek, m.slots[0].provider, m.slots[0].alias, m.tzOffsetMinutes, m.guardSlot[0]);
  updateBalanceCard(1, m.xixiapi, m.slots[1].provider, m.slots[1].alias, m.tzOffsetMinutes, m.guardSlot[1]);
  if(cardTitleChanged_) { cardTitleChanged_ = false; updateFocusStyle(); }
  (void)bodyFont; (void)titleFont;
}
bool Ui::handleKey(KeyEvent ev) {
  if(ev == KeyEvent::None) return false;
  if(page_ == Page::Photo) {
    if(ev == KeyEvent::KeyLong) { leavePhoto(); Serial.println("[ui] photo -> dashboard"); return true; }
    if(ev == KeyEvent::KeyShort) { photoPrevRequest_ = true; Serial.println("[ui] photo previous"); return true; }
    if(ev == KeyEvent::BootShort) { photoNextRequest_ = true; Serial.println("[ui] photo next"); return true; }
    if(ev == KeyEvent::BootLong) { photoPauseRequest_ = true; Serial.println("[ui] photo pause toggle"); return true; }
    return false;
  }
  if(page_ == Page::Settings) {
    if(settingsConfirm_) {
      if(ev == KeyEvent::BootShort) {
        settingsConfirm_ = false; clearCredentialsRequest_ = true;
        if(settingsConfirmBox_) lv_obj_add_flag(settingsConfirmBox_, LV_OBJ_FLAG_HIDDEN);
        Serial.println("[ui] clear credentials confirmed");
        showDashboard();
        return true;
      }
      if(ev == KeyEvent::KeyShort || ev == KeyEvent::KeyLong || ev == KeyEvent::BootLong) {
        settingsConfirm_ = false; settingsNotice_[0] = '\0';
        if(settingsConfirmBox_) lv_obj_add_flag(settingsConfirmBox_, LV_OBJ_FLAG_HIDDEN);
        Serial.println("[ui] clear credentials cancelled");
        return true;
      }
      return false;
    }
    if(ev == KeyEvent::KeyLong) { showDashboard(); Serial.println("[ui] settings -> dashboard"); return true; }
    if(ev == KeyEvent::KeyShort) { settingsSel_ = (settingsSel_ + 1) % 7; settingsNotice_[0] = '\0'; Serial.printf("[ui] settings select=%d\n", settingsSel_); return true; }
    if(ev == KeyEvent::BootShort) {
      settingsNotice_[0] = '\0';
      if(settingsSel_ == 4) {
        settingsConfirm_ = true;
        if(settingsConfirmBox_) lv_obj_clear_flag(settingsConfirmBox_, LV_OBJ_FLAG_HIDDEN);
        Serial.println("[ui] clear credentials confirm-open");
        return true;
      }
      if(settingsSel_ == 5) { showPhotoPage(); Serial.println("[ui] settings -> photo frame"); return true; }
      if(settingsSel_ == 6) { settingsAction_ = SettingsAction::TogglePhotoUi; Serial.println("[ui] settings action=photo-ui"); return true; }
      switch(settingsSel_) {
        case 0: settingsAction_ = SettingsAction::ToggleAnimations; break;
        case 1: settingsAction_ = SettingsAction::ToggleLanguage; break;
        case 2: settingsAction_ = SettingsAction::TimezonePlus; break;
        case 3: settingsAction_ = SettingsAction::PollNext; break;
        default: break;
      }
      Serial.printf("[ui] settings action=%d\n", static_cast<int>(settingsAction_));
      return true;
    }
    if(ev == KeyEvent::BootLong && settingsSel_ == 2) {
      settingsNotice_[0] = '\0'; settingsAction_ = SettingsAction::TimezoneMinus;
      Serial.println("[ui] settings action=tz-minus");
      return true;
    }
    return false;
  }
  if(page_ == Page::Environment) {
    if(ev == KeyEvent::KeyShort || ev == KeyEvent::KeyLong) { showDashboard(); Serial.println("[ui] environment -> dashboard"); return true; }
    if(ev == KeyEvent::BootShort) { envRangeIdx_ = (envRangeIdx_ + 1) % 3; envLogPage_ = 0; envDirty_ = true; Serial.printf("[ui] env range=%d\n", envRangeIdx_); return true; }
    if(ev == KeyEvent::BootLong) { ++envLogPage_; envDirty_ = true; Serial.printf("[ui] env log page=%u\n", static_cast<unsigned>(envLogPage_ + 1)); return true; }
    return false;
  }
  if(page_ == Page::Detail) {
    if(ev == KeyEvent::KeyShort) { showDashboard(); Serial.println("[ui] detail -> dashboard"); return true; }
    if(ev == KeyEvent::BootShort) {
      refreshOne_[detailView_] = true;
      setDetailNotice(L("已排队刷新", "REFRESH QUEUED"), 1800);
      Serial.printf("[ui] refresh queued from detail for %s\n", detailView_ == 0 ? "DEEPSEEK" : "XIXIAPI");
      return true;
    }
    if(ev == KeyEvent::BootLong) {
      refreshAll_ = true; refreshOne_[0] = refreshOne_[1] = true;
      setDetailNotice(L("已排队刷新全部", "REFRESH QUEUED: ALL"), 1800);
      Serial.println("[ui] refresh queued for all from detail");
      return true;
    }
    return false;
  }
  if(ev == KeyEvent::KeyShort) {
    focus_ = (focus_ + 1) % 3;
    hintIsTransient_ = false; hintUntilMs_ = 0;
    updateFocusStyle();
    Serial.printf("[ui] focus -> slot%d %s\n", focus_, focus_ == 2 ? "ENVIRONMENT" : (lastBalanceTitle_[focus_][0] ? lastBalanceTitle_[focus_] : "ACCOUNT"));
    return true;
  }
  if(ev == KeyEvent::KeyLong) {
    showSettings();
    Serial.println("[ui] dashboard -> settings");
    return true;
  }
  if(ev == KeyEvent::BootShort) {
    if(focus_ == 2) { showEnvironment(); Serial.println("[ui] open environment history"); return true; }
    showDetail(focus_);
    Serial.printf("[ui] open detail: slot%d %s\n", focus_, lastBalanceTitle_[focus_][0] ? lastBalanceTitle_[focus_] : "ACCOUNT");
    return true;
  }
  if(ev == KeyEvent::BootLong) {
    refreshAll_ = true; refreshOne_[0] = refreshOne_[1] = true;
    hintIsTransient_ = true; hintUntilMs_ = millis() + 1800;
    lv_label_set_text(hintLabel_, L("正在刷新全部", "REFRESHING ALL"));
    Serial.println("[ui] refresh queued for all");
    return true;
  }
  return false;
}
bool Ui::takeRefreshRequest(bool all) {
  if(all) {
    const bool v = refreshAll_;
    refreshAll_ = false;
    if(v) refreshOne_[0] = refreshOne_[1] = false;
    return v;
  }
  const bool v = refreshOne_[0] || refreshOne_[1];
  refreshOne_[0] = refreshOne_[1] = false;
  return v;
}

void Ui::startEntranceAnimation(uint32_t nowMs) {
  entrancePending_ = false;
  entranceRunning_ = true;
  entranceStartMs_ = nowMs;
  // Start below the final position; the wipe rule grows from zero width.
  for(int i = 0; i < 2; ++i) if(card_[i]) lv_obj_set_y(card_[i], 138 + 10);
  for(int i = 0; i < 2; ++i) if(rules_[i]) lv_obj_set_width(rules_[i], 0);
}

void Ui::stepEntranceAnimation(uint32_t nowMs) {
  const uint32_t elapsed = nowMs - entranceStartMs_;
  // 384 ms is ~6 frames on a 16 Hz-refreshing reflective panel.
  const float t = std::min(1.0f, static_cast<float>(elapsed) / 384.0f);
  const float s = easeOutBack(t);
  for(int i = 0; i < 2; ++i) {
    uint32_t local = elapsed > static_cast<uint32_t>(i * 48) ? elapsed - static_cast<uint32_t>(i * 48) : 0;
    const float ti = std::min(1.0f, static_cast<float>(local) / 384.0f);
    const float si = easeOutBack(ti);
    if(card_[i]) lv_obj_set_y(card_[i], 138 + static_cast<int>(lroundf((1.0f - si) * 10.0f)));
  }
  for(int i = 0; i < 2; ++i) if(rules_[i]) {
    const float ruleT = std::min(1.0f, t * 1.4f);
    lv_obj_set_width(rules_[i], static_cast<int>(lroundf(372.0f * (1.0f - (1.0f - ruleT) * (1.0f - ruleT)))));
  }
  (void)s;
  if(t >= 1.0f) {
    for(int i = 0; i < 2; ++i) {
      if(card_[i]) lv_obj_set_y(card_[i], 138);
      if(rules_[i]) lv_obj_set_width(rules_[i], 372);
    }
    entranceRunning_ = false;
  }
}

void Ui::tick(uint32_t nowMs) {
  if(detailNoticeUntilMs_ != 0 && static_cast<int32_t>(nowMs - detailNoticeUntilMs_) >= 0) {
    detailNoticeUntilMs_ = 0; detailNotice_[0] = '\0';
    if(detailNoticeLabel_) setTextIfChanged(detailNoticeLabel_, lastDetailNotice_, sizeof(lastDetailNotice_), detailNotice_);
  }
  if(hintIsTransient_ && static_cast<int32_t>(nowMs - hintUntilMs_) >= 0) {
    hintIsTransient_ = false;
    if(hintLabel_) { char h[64]; const char* nm = focus_ == 2 ? L("温湿度", "ENV") : (focus_ < 2 && lastBalanceTitle_[focus_][0] ? lastBalanceTitle_[focus_] : "DeepSeek"); snprintf(h, sizeof(h), "%s%s", L("焦点：", "FOCUS: "), nm); lv_label_set_text(hintLabel_, h); }
  }
  if(animationsEnabled_) {
    if(entrancePending_ && static_cast<int32_t>(nowMs - entranceStartMs_) >= 0) startEntranceAnimation(nowMs);
    if(entranceRunning_) stepEntranceAnimation(nowMs);
  } else if(entrancePending_ || entranceRunning_) finishEntrance();
}
