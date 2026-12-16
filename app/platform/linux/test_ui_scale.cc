// Arithmetic and view bindings only. Real rendering and input need the
// independent desktop checks; no monitor scale is set by this program.
#include "find_scale.h"
#include "window_layout.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

namespace {
using rooted::linux_pilot::ApplyFindMetrics;
using rooted::linux_pilot::FindMetrics;
using rooted::linux_pilot::PilotWindowSize;
using rooted::linux_pilot::UiScale;
#define CHECK_UI(condition) do { if (!(condition)) { \
  std::fprintf(stderr, "scale check failed at %d: %s\n", __LINE__, #condition); return false; \
} } while (false)

struct Mode { const char* key; int factor; };
constexpr Mode modes[] = {{"auto", 100}, {"80", 80}, {"90", 90}, {"110", 110},
                          {"125", 125}, {"150", 150}, {"175", 175}, {"200", 200}};

bool Inside(const CefRect& rect, int width, int height) {
  return !rect.IsEmpty() && rect.x >= 0 && rect.y >= 0 &&
         rect.x <= width - rect.width && rect.y <= height - rect.height;
}

bool Inputs() {
  for (auto key : {"", "AUTO", " auto", " 90", "90 ", "0", "79", "101", "120", "201",
                   "200.0", "-90", "+90", "090", "1e2", "200%", "١٠٠", "2147483648"}) {
    CHECK_UI(!UiScale::Valid(key));
    CHECK_UI(UiScale(key).percent() == 100 && UiScale(key).ZoomLevel() == 0.0);
  }
  CHECK_UI(!UiScale::Valid(std::string_view("100\0x", 5)));
  CHECK_UI(UiScale::Valid("100") && UiScale("100").ZoomLevel() == 0.0);
  CHECK_UI(UiScale("auto").StripHeight(true) == 90);
  CHECK_UI(UiScale().StripHeight(false) == 64);
  using rooted::linux_pilot::ChromeDock;
  CHECK_UI(UiScale().SideStripWidth(1080) == 264);
  CHECK_UI(UiScale("200").SideStripWidth(640) == 320);
  CHECK_UI(UiScale("200").SideStripWidth(401) == 201);
  const CefRect left(0, 0, 264, 740), right(816, 0, 264, 740), bottom(0, 650, 1080, 90);
  CHECK_UI(UiScale().DockPopup(ChromeDock::Left, left, 1080, 740, 322, 422) ==
           CefRect(272, 8, 322, 422));
  CHECK_UI(UiScale().DockPopup(ChromeDock::Right, right, 1080, 740, 406, 450) ==
           CefRect(402, 8, 406, 450));
  CHECK_UI(UiScale().DockPopup(ChromeDock::Bottom, bottom, 1080, 740, 322, 422) ==
           CefRect(750, 220, 322, 422));
  CHECK_UI(UiScale().DockSuggestions(ChromeDock::Bottom, bottom, 1080, 740,
                                    118, 51, 60, 395, 3, 0) == CefRect(118, 466, 395, 180));
  CHECK_UI(UiScale().DockSuggestions(ChromeDock::Right, right, 1080, 740,
                                    8, 63, 90, 245, 3, 120) == CefRect(488, 63, 320, 120));
  CHECK_UI(UiScale("200").DockPopup(ChromeDock::Left, CefRect(0, 0, 320, 420),
                                   640, 420, 406, 450) == CefRect(336, 16, 288, 388));
  CHECK_UI(UiScale().DockPopup(ChromeDock::Right, CefRect(12, 0, 264, 420),
                              276, 420, 406, 450).IsEmpty());
  CHECK_UI(UiScale().Menu(1080, 740) == CefRect(750, 38, 322, 422));
  CHECK_UI(UiScale().Confirm(1080, 740, false) == CefRect(310, 250, 460, 240));
  CHECK_UI(UiScale().Confirm(1080, 740, true) == CefRect(310, 236, 460, 268));
  CHECK_UI(UiScale("125").Confirm(1081, 741, true) == CefRect(253, 203, 575, 335));
  CHECK_UI(UiScale("200").Confirm(640, 360, true) == CefRect(0, 0, 640, 360));
  CHECK_UI(UiScale("80").Confirm(1, 1, false) == CefRect(0, 0, 1, 1));
  CHECK_UI(UiScale().Session(1080, 650) == CefRect(8, 8, 1064, 68));
  CHECK_UI(UiScale().Session(1, 1) == CefRect(0, 0, 1, 1));
  CHECK_UI(UiScale("200").Session(640, 96) == CefRect(16, 16, 608, 64));
  for (const auto& mode : modes) {
    const UiScale scale(mode.key);
    const int gap = scale.Dip(8);
    for (int edge : {360, 520, 760}) {
      const int width = edge * mode.factor / 100 + gap * 2;
      for (int offset : {-1, 0, 1}) {
        const auto css = edge == 760 ? (offset > 0 ? 68 : 116) :
                         edge == 520 ? (offset > 0 ? 116 : 180) : (offset > 0 ? 180 : 246);
        const auto rect = scale.Session(width + offset, 720);
        CHECK_UI(rect.width == width + offset - gap * 2 && rect.x == gap && rect.y == gap);
        CHECK_UI(rect.height == std::lround(css * mode.factor / 100.0));
      }
    }
  }
  CHECK_UI(UiScale().Downloads(1080, 740, true) == CefRect(666, 94, 406, 450));
  CHECK_UI(UiScale().Downloads(1080, 740, false) == CefRect(666, 68, 406, 450));
  CHECK_UI(UiScale().Suggestions(1080, 740, 118, 60, 395, 3, 0) == CefRect(118, 64, 395, 180));
  CHECK_UI(UiScale("125").StripHeight(true) == 113);
  CHECK_UI(UiScale("125").Suggestions(1080, 740, 118.3, 60.3, 395.1, 3, 191) ==
        CefRect(148, 80, 494, 239));
  CHECK_UI(UiScale("200").Menu(640, 420) == CefRect(16, 76, 608, 328));
  CHECK_UI(UiScale("200").Downloads(640, 420, true) == CefRect(16, 188, 608, 216));
  const auto nan = std::numeric_limits<double>::quiet_NaN();
  const auto inf = std::numeric_limits<double>::infinity();
  for (double invalid : {nan, inf, -inf}) {
    CHECK_UI(UiScale().Dip(invalid) == 0);
    CHECK_UI(UiScale().Suggestions(1080, 740, invalid, 60, 395, 3, 0).IsEmpty());
    CHECK_UI(UiScale().Suggestions(1080, 740, 20, invalid, 395, 3, 0).IsEmpty());
    CHECK_UI(UiScale().Suggestions(1080, 740, 20, 60, invalid, 3, 0).IsEmpty());
  }
  for (int bad : {-2147483647, -1, 0}) {
    CHECK_UI(UiScale().Session(bad, 420).IsEmpty());
    CHECK_UI(UiScale().Session(1080, bad).IsEmpty());
    CHECK_UI(UiScale().Confirm(bad, 420, true).IsEmpty());
    CHECK_UI(UiScale().Confirm(1080, bad, false).IsEmpty());
    CHECK_UI(UiScale().Menu(bad, 420).IsEmpty());
    CHECK_UI(UiScale().Downloads(1080, bad, true).IsEmpty());
    CHECK_UI(UiScale().Suggestions(bad, 740, 20, 60, 395, 3, 0).IsEmpty());
    CHECK_UI(UiScale().Suggestions(1080, 740, 20, 60, bad, 3, 0).IsEmpty());
    CHECK_UI(UiScale().Suggestions(1080, 740, 20, 60, 395, bad, 0).IsEmpty());
  }
  CHECK_UI(UiScale().Suggestions(1080, 740, 118, 60, 395, 13, 0).IsEmpty());
  return true;
}

bool ChatDock(const Mode& mode) {
  const UiScale scale(mode.key);
  const int page = std::max(320, (320 * mode.factor + 50) / 100);
  const int minimum = (280 * mode.factor + 50) / 100;
  const int target = (410 * mode.factor + 50) / 100;
  CHECK_UI(scale.ChatWidth(std::numeric_limits<int>::min()) == 0);
  CHECK_UI(scale.ChatWidth(std::numeric_limits<int>::max()) == target);
  CHECK_UI(scale.ChatWidth(page + minimum - 1) == 0);
  CHECK_UI(scale.ChatWidth(page + minimum) == minimum);
  CHECK_UI(scale.ChatWidth(page + target) == target);
  for (int width = 0; width <= 2560; ++width) {
    const int panel = scale.ChatWidth(width);
    CHECK_UI(panel == (width < page + minimum ? 0 : std::min(target, width - page)));
    CHECK_UI(!panel || (panel >= minimum && width - panel >= page));
  }
  return true;
}

bool Window(const Mode& mode, const CefSize& view, double dpr) {
  const UiScale scale(mode.key);
  CHECK_UI(UiScale::Valid(mode.key) && scale.percent() == mode.factor);
  const int w = view.width, h = view.height;
  const double ratio = mode.factor / 100.0;
  CHECK_UI(std::abs(std::pow(1.2, scale.ZoomLevel()) - ratio) < 1e-9);
  const int margin = std::lround(8 * ratio);
  const auto chat = scale.ChatWidth(w);
  CHECK_UI(chat <= std::lround(410 * ratio));
  if (chat) {
    CHECK_UI(w - chat >= 320 && w - chat >= std::lround(320 * ratio));
    CHECK_UI(chat >= std::lround(280 * ratio));
    if (w >= 1600)
      CHECK_UI(std::abs(chat * dpr - 410 * ratio * dpr) <= dpr * .5 + 1e-7);
  }
  const auto menu = scale.Menu(w, h);
  CHECK_UI(Inside(menu, w, h));
  CHECK_UI(menu.x + menu.width == w - margin && menu.y == std::lround(38 * ratio));
  for (bool downloads : {false, true}) {
    const auto confirm = scale.Confirm(w, h, downloads);
    CHECK_UI(Inside(confirm, w, h));
    CHECK_UI(confirm.width == std::min(w, static_cast<int>(std::lround(460 * ratio))));
    CHECK_UI(confirm.height == std::min(h, static_cast<int>(std::lround((downloads ? 268 : 240) * ratio))));
    CHECK_UI(std::abs(w - confirm.width - 2 * confirm.x) <= 1);
    CHECK_UI(std::abs(h - confirm.height - 2 * confirm.y) <= 1);
  }
  for (bool bar : {true, false}) {
    const int strip = scale.StripHeight(bar);
    const double painted = (bar ? 90 : 64) * ratio * dpr;
    // Rounding up in whole DIPs may add < 1 DIP, not another display factor.
    CHECK_UI(strip * dpr >= painted - 1e-7 && strip * dpr < painted + dpr - 1e-7);
    const auto card = scale.Downloads(w, h, bar);
    CHECK_UI(Inside(card, w, h));
    CHECK_UI(card.y == strip + std::lround(4 * ratio));
    CHECK_UI(card.x + card.width == w - margin && card.height + card.y <= h - margin);
    CHECK_UI(strip + FindMetrics::For(scale, w).height < h);
    for (int find : {0, FindMetrics::For(scale, w).height}) {
      const int room = h - strip - find;
      const auto banner = scale.Session(w, room);
      CHECK_UI(Inside(banner, w, room) && banner.x == margin && banner.y == margin);
      const int wide = banner.width * 100;
      const int css = wide > 760 * mode.factor ? 68 : wide > 520 * mode.factor ? 116 :
                      wide > 360 * mode.factor ? 180 : 246;
      CHECK_UI(banner.width == w - margin * 2);
      CHECK_UI(banner.height == std::min(room - 2 * margin, static_cast<int>(std::lround(css * ratio))));
    }
  }
  for (double left : {-1.e90, -1., 0., 91.35, 1080., 1.e90}) {
    for (int measured : {-1, 0, 1, 151, 392, 4096, 2147483647}) {
      const auto box = scale.Suggestions(w, h, left, 61.25, 384.5, 5, measured);
      CHECK_UI(Inside(box, w, h));
      CHECK_UI(box.y == scale.Dip(61.25) + std::lround(4 * scale.Dip(96) / 96.0));
      CHECK_UI(box.height <= scale.Dip(392));
      if (measured == 1) CHECK_UI(box.height == scale.Dip(1));
    }
  }
  return true;
}

bool FindStrip(const Mode& mode) {
  // View doubles provide only the layout methods. Scaling must never write
  // search text or selection, issue Find(), or take focus.
  struct Field {
    std::string font;
    int changes = 0;
    void SetFontList(const std::string& value) { font = value; ++changes; }
  } field;
  struct Button : Field {
    CefSize min, max;
    void SetMinimumSize(const CefSize& size) { min = size; }
    void SetMaximumSize(const CefSize& size) { max = size; }
  } count, previous, next, close;
  FindMetrics old;
  const UiScale scale(mode.key);
  for (int width : {1080, 640, 500, 420, 320, 280, 240, 320, 500, 640, 1080}) {
    const auto metrics = FindMetrics::For(scale, width);
    ApplyFindMetrics(old, metrics, field, count, previous, next, close);
    CHECK_UI(field.changes == 1 && field.font == "sans-serif, " + std::to_string(scale.Dip(14)) + "px");
    CHECK_UI(count.max.width == metrics.status_width && count.min.width == count.max.width);
    for (const auto* button : {&previous, &next, &close}) {
      CHECK_UI(button->max.width == metrics.button_width && button->min.width == button->max.width);
      CHECK_UI(button->max.height + 2 * FindMetrics::kVertical == metrics.height);
      CHECK_UI(button->min.height >= 22 && !button->font.empty());
    }
    const int room = width - FindMetrics::kFixed;
    const int edit = room - count.max.width - previous.max.width - next.max.width - close.max.width;
    CHECK_UI(edit >= std::min(room / 3, scale.Dip(96)));
    old = metrics;
  }
  CHECK_UI(old == FindMetrics::For(scale, 0));
  return true;
}
}  // namespace

int main() {
  if (!Inputs()) return 1;
  int screens = 0;
  for (const auto& mode : modes) {
    if (!FindStrip(mode) || !ChatDock(mode)) return 1;
    for (double dpr : {1., 1.25, 1.5, 1.75, 2.}) {
      for (auto pixels : {CefSize(1280, 720), CefSize(1366, 768), CefSize(1600, 900),
                          CefSize(1920, 1080), CefSize(2560, 1440), CefSize(3840, 2160)}) {
        const CefRect work(-1600, 18, static_cast<int>(pixels.width / dpr),
                           static_cast<int>(pixels.height / dpr));
        const auto size = PilotWindowSize(work);
        if (!Window(mode, size, dpr)) return 1;
        ++screens;
      }
      for (auto narrow : {CefSize(320, 420), CefSize(500, 350), CefSize(640, 420)}) {
        if (!Window(mode, narrow, dpr)) return 1;
        ++screens;
      }
    }
  }
  std::printf("PASS %d layout cases, 8 interface scales, 5 simulated DPRs; no live desktop\n", screens);
  return 0;
}
