#include "ui/trend_dialog.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "alarm_policy.h"
#include "disp_trend_decimate.h"
#include "disp_trend_feed.h"
#include "disp_trend_model.h"
#include "disp_trend_policy.h"
#include "ui/alarm_layer.h"
#include "ui/baby_widgets.h"
#include "ui/theme.h"
#include "system/trend_persist.h"

using namespace babyw;

namespace {

const char *TAG = "trend";

// Windows 4 h / 12 h / 24 h (trend_window_slots). Always 5 hour labels (4
// stretches): every hour, every 3 h, every 6 h. Vertical grid every 15 min,
// every hour and every 2 h; the lines that fall on a label are drawn stronger
// (on_draw_part).
constexpr int kGridStepSlots[TREND_WINDOW_COUNT] = {90, 360, 720};
constexpr int kLabelSegments                     = 4;
constexpr uint16_t kHDivLines                    = 3; // with the 3 labels of the Y axis

// The charts work in tenths (36.7 C is 367), the unit of the model: the trace
// moves with 0.1 C and nothing is converted when drawing. The labels of the Y
// axis undo it (on_draw_part).
constexpr int kYScale = 10;

// Scales of the current display (main.h: TEMP_CHART_*, HUM_CHART_*).
constexpr int kTempMin = 20;
constexpr int kTempMax = 40;
constexpr int kHumMin  = 10;
constexpr int kHumMax  = 100;

// Geometry of ui/TelemetryHistory.cpp: card 760 x 450, content 740 x 430. The
// labels of the Y axis are drawn to the left of the chart itself, so the gap
// up to the edge of the content is what gives them room; the last label of
// the X axis is centred on the right edge of the data area and needs some
// 16 px beyond the chart.
constexpr int kCardW         = 760;
constexpr int kCardH         = 450;
constexpr lv_coord_t kChartX = 44;
constexpr lv_coord_t kChartW = 672;
constexpr lv_coord_t kChartH = 96;
// Only the bottom chart (humidity) carries the ticks and the hours of the X
// axis: the three vertical grids share their geometry, so the hour read there
// is good for the three traces.
constexpr lv_coord_t kXTickDrawSize = 24;

// The set point is purple so that it is not taken for an alarm priority nor
// for one of the three measurements (green, cyan, blue: the colours of the
// charts of the current display).
constexpr uint32_t kColorSetpoint    = 0x8E24AA;
constexpr uint32_t kColorMarkHigh    = 0xD32F2F;
constexpr uint32_t kColorMarkMedium  = 0xF57C00;
constexpr uint32_t kColorMarkLow     = 0xC9A000;
constexpr uint32_t kColorMarkCleared = 0x2E7D32;

constexpr int kCharts                = 3; // air, skin, humidity
constexpr int kMeasSeries[kCharts]   = {TREND_AIR, TREND_SKIN, TREND_HUM};
constexpr int kSpSeries[kCharts]     = {TREND_SP_AIR, TREND_SP_SKIN, TREND_SP_HUM};
constexpr uint32_t kColorMeas[kCharts] = {0x00FF00, 0x00E0E0, 0x3B82F6};
constexpr lv_coord_t kLabelY[kCharts] = {38, 160, 280};
constexpr lv_coord_t kChartY[kCharts] = {58, 178, 298};

static_assert(sizeof(lv_coord_t) == sizeof(int16_t),
              "the decimation writes int16 straight into the points of the chart");

// The whole model (ring of 103 680 B, alarm marks, clock) lives in one block
// of PSRAM reserved once: nothing of it is in internal RAM, the scarce one of
// the display. Without the block the trend records nothing and the view
// stays empty; the unit starts and monitors all the same.
TrendModel *s_model = nullptr;

DispTrendFeed s_feed;

Card s_card             = {};
lv_obj_t *s_title       = nullptr;
lv_obj_t *s_window_dd   = nullptr;
lv_obj_t *s_utc         = nullptr;
lv_obj_t *s_chart[kCharts]            = {};
lv_chart_series_t *s_ser_meas[kCharts] = {};
lv_chart_series_t *s_ser_sp[kCharts]   = {};
lv_obj_t *s_chart_label[kCharts]      = {};
lv_obj_t *s_leg_raised   = nullptr;
lv_obj_t *s_leg_cleared  = nullptr;
lv_obj_t *s_leg_setpoint = nullptr;

int s_axis_idx       = -1; // window the axes are set for
int64_t s_drawn_slot = -1; // "now" of the last redraw
// Window of the last redraw: the alarm marks and the hours of the axis are
// placed against it, not against the "now" of the moment of drawing, so that
// they stay in line with the series already written.
int64_t s_draw_start = 0;
int64_t s_draw_total = 0;
int64_t s_draw_now   = 0;
bool s_need_redraw   = false;

// What the persistence needs (system/trend_persist.h), as of the last
// refresh: read by the storage pass of the same task, outside the lock.
TrendPersistInput s_persist_in = {};
// The persistence restored the files into the model: redraw on the next
// refresh, under the lock.
bool s_persist_redraw = false;
int s_prev_lock_mode  = 0;

// What the last refresh saw, for the callbacks that have no frame.
bool s_can_open       = false;
bool s_tz_known       = false;
int32_t s_tz_seconds  = 0;

// Bench.
std::atomic<uint32_t> s_fill_req{0};
portMUX_TYPE s_status_mux = portMUX_INITIALIZER_UNLOCKED;
TrendBenchStatus s_status = {};
uint32_t s_clears         = 0;
uint32_t s_redraws        = 0;
uint32_t s_redraw_us      = 0;
uint32_t s_redraw_max_us  = 0;

int64_t mono_ms()
{
  return esp_timer_get_time() / 1000;
}

bool is_open()
{
  return s_card.overlay != nullptr && !lv_obj_has_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

int window_idx()
{
  const uint16_t idx = s_window_dd != nullptr ? lv_dropdown_get_selected(s_window_dd) : 0;
  return idx >= TREND_WINDOW_COUNT ? 0 : static_cast<int>(idx);
}

// Seconds UTC of now as the board counts them, 0 without a time.
uint32_t epoch_now(const BoardClock &c)
{
  if (!c.time_known || c.board_time.epoch == 0) {
    return 0;
  }
  return c.board_time.epoch + c.board_time_age_ms / 1000u;
}

// Something of more priority takes the screen: an alarm present or latched
// (its band must be seen and reached) or a state of the board that is not
// current (the link-lost notice). This view has no alarm information of its
// own that would make up for covering them.
bool must_yield(const UiFrame &frame)
{
  const DispState &st = frame.snap->state;
  return !frame.state_live || st.alarmBitmask != 0 || st.latchedBitmask != 0;
}

void close_view()
{
  // The open list of a dropdown is moved to the top layer and closing the
  // dropdown only hides it: closed here it is not left in view over
  // everything once the card is hidden.
  if (s_window_dd != nullptr) {
    lv_dropdown_close(s_window_dd);
  }
  if (s_card.overlay != nullptr) {
    lv_obj_add_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  }
}

// Text of label k (0..kLabelSegments) of the X axis, against the window of the
// last redraw. With the clock of the model synchronised a slot is epoch / 10,
// so the hour comes straight (local with the zone of the board; UTC, and
// marked so on the card, while the board knows no zone); otherwise time
// backwards "-h:mm" with "0:00" at the right edge, which is now.
void x_label_text(int k, char *out, size_t len)
{
  int64_t slot = s_draw_start + (s_draw_total * k) / kLabelSegments;
  if (slot > s_draw_now) {
    slot = s_draw_now;
  }
  if (s_model != nullptr && s_model->clock.synced && slot >= 0) {
    const time_t t = static_cast<time_t>(slot * TREND_SLOT_SECONDS) + static_cast<time_t>(s_tz_seconds);
    struct tm tmv = {};
    gmtime_r(&t, &tmv);
    snprintf(out, len, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
    return;
  }
  const int64_t back_s = (s_draw_now - slot) * TREND_SLOT_SECONDS;
  const int mins       = static_cast<int>(back_s / 60);
  if (mins <= 0) {
    snprintf(out, len, "0:00");
  } else {
    snprintf(out, len, "-%d:%02d", mins / 60, mins % 60);
  }
}

// One drawing hook for the three charts: the labels of the Y axis undo the
// scale (367 is "36"), the labels of the X axis are hours, and the vertical
// lines of the grid that fall on an hour label are stronger than the ones in
// between.
void on_draw_part(lv_event_t *e)
{
  lv_obj_draw_part_dsc_t *dsc = lv_event_get_draw_part_dsc(e);
  if (dsc == nullptr || dsc->class_p != &lv_chart_class) {
    return;
  }
  if (dsc->type == LV_CHART_DRAW_PART_TICK_LABEL && dsc->text != nullptr) {
    if (dsc->id == LV_CHART_AXIS_PRIMARY_Y) {
      lv_snprintf(dsc->text, dsc->text_length, "%d", static_cast<int>(dsc->value / kYScale));
    } else if (dsc->id == LV_CHART_AXIS_PRIMARY_X) {
      x_label_text(static_cast<int>(dsc->value), dsc->text, dsc->text_length);
    }
    return;
  }
  if (dsc->type == LV_CHART_DRAW_PART_DIV_LINE_VER && dsc->line_dsc != nullptr) {
    const int idx             = window_idx();
    const int n               = trend_window_slots(idx);
    const int lines_per_label = (n / kLabelSegments) / kGridStepSlots[idx]; // 4 / 3 / 3
    const bool major          = (dsc->id % static_cast<uint32_t>(lines_per_label)) == 0;
    dsc->line_dsc->opa        = major ? LV_OPA_40 : LV_OPA_20;
  }
}

lv_color_t mark_color(TrendMarkKind kind)
{
  switch (kind) {
    case TREND_MARK_HIGH:
      return lv_color_hex(kColorMarkHigh);
    case TREND_MARK_MEDIUM:
      return lv_color_hex(kColorMarkMedium);
    case TREND_MARK_LOW:
      return lv_color_hex(kColorMarkLow);
    case TREND_MARK_CLEARED:
    default:
      return lv_color_hex(kColorMarkCleared);
  }
}

// One trace, drawn here and not by the chart. With more points than pixels
// LVGL 8.4 draws one vertical line per column between the lowest and the
// highest point of that column, but it starts that range at the first point
// of the series even when it is "no data" (draw_series_line of lv_chart.c):
// a curve whose window starts without data came out, at its first reading,
// as a line up to the top of the scale, a reading that never was (the
// current display shows it). Here a column spans only its valid points,
// joined to the reading just before when there is one.
void draw_trace(lv_draw_ctx_t *dc, const lv_area_t &a, const lv_chart_series_t *ser, lv_color_t color,
                int lo, int hi)
{
  const int16_t *pts = static_cast<const int16_t *>(ser->y_points);
  const int w        = lv_area_get_width(&a);
  const int h        = lv_area_get_height(&a);
  if (pts == nullptr || w <= 1 || h <= 1 || hi <= lo) {
    return;
  }
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = color;
  d.width = 2;
  d.opa   = LV_OPA_COVER;

  int col         = -1;
  bool have       = false;
  bool prev_valid = false;
  int prev_y = 0, y_min = 0, y_max = 0;
  auto flush = [&]() {
    if (!have) {
      return;
    }
    const lv_point_t p1 = {static_cast<lv_coord_t>(a.x1 + col), static_cast<lv_coord_t>(y_min)};
    // Two points at the same height draw nothing: one pixel more.
    const lv_point_t p2 = {p1.x, static_cast<lv_coord_t>(y_max == y_min ? y_max + 1 : y_max)};
    lv_draw_line(dc, &d, &p1, &p2);
  };
  for (int i = 0; i < TREND_CHART_POINTS; i++) {
    const int x = ((w - 1) * i) / (TREND_CHART_POINTS - 1);
    if (x != col) {
      flush();
      col  = x;
      have = false;
    }
    if (pts[i] == static_cast<int16_t>(LV_CHART_POINT_NONE)) {
      prev_valid = false;
      continue;
    }
    int y = a.y2 - ((static_cast<int>(pts[i]) - lo) * (h - 1)) / (hi - lo);
    y     = y < a.y1 ? a.y1 : (y > a.y2 ? a.y2 : y); // off the scale: at its edge
    if (!have) {
      have  = true;
      y_min = y_max = y;
      if (prev_valid) {
        y_min = prev_y < y_min ? prev_y : y_min;
        y_max = prev_y > y_max ? prev_y : y_max;
      }
    } else {
      y_min = y < y_min ? y : y_min;
      y_max = y > y_max ? y : y_max;
    }
    prev_valid = true;
    prev_y     = y;
  }
  flush();
}

// After the chart has drawn its grid: the set point, the measurement over it
// and, over both, the alarm marks: one vertical line for each event in view.
// Raised: solid, in the colour of the priority; gone: dashed green.
void on_draw_post(lv_event_t *e)
{
  lv_obj_t *chart   = lv_event_get_target(e);
  lv_draw_ctx_t *dc = lv_event_get_draw_ctx(e);
  if (chart == nullptr || dc == nullptr || s_model == nullptr) {
    return;
  }
  lv_area_t a;
  lv_obj_get_content_coords(chart, &a);
  const int w = lv_area_get_width(&a);
  if (w <= 0) {
    return;
  }
  for (int i = 0; i < kCharts; i++) {
    if (chart == s_chart[i]) {
      const bool hum = i == kCharts - 1;
      const int lo   = (hum ? kHumMin : kTempMin) * kYScale;
      const int hi   = (hum ? kHumMax : kTempMax) * kYScale;
      draw_trace(dc, a, s_ser_sp[i], lv_color_hex(kColorSetpoint), lo, hi);
      draw_trace(dc, a, s_ser_meas[i], lv_color_hex(kColorMeas[i]), lo, hi);
    }
  }
  if (s_draw_total <= 0 || s_model->events.count == 0) {
    return;
  }
  for (int i = 0; i < s_model->events.count; i++) {
    TrendEvent ev;
    if (!trend_events_get(&s_model->events, i, &ev)) {
      break;
    }
    const int px = trend_slot_to_px(ev.slot, s_draw_start, s_draw_total, w);
    if (px < 0) {
      continue;
    }
    const TrendMarkKind kind = trend_mark_kind(ev.priority, ev.raised);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = mark_color(kind);
    d.width = 2;
    d.opa   = LV_OPA_COVER;
    if (kind == TREND_MARK_CLEARED) {
      d.dash_width = 4;
      d.dash_gap   = 3;
    }
    const lv_point_t p1 = {static_cast<lv_coord_t>(a.x1 + px), a.y1};
    const lv_point_t p2 = {static_cast<lv_coord_t>(a.x1 + px), a.y2};
    lv_draw_line(dc, &d, &p1, &p2);
  }
}

// Grid and ticks of the X axis for window idx. Work only when the window
// changes: these calls invalidate the chart. The number of points never
// changes, so a change of window does not move the series.
void apply_axis(int idx)
{
  if (idx == s_axis_idx) {
    return;
  }
  s_axis_idx          = idx;
  const int n         = trend_window_slots(idx);
  const uint16_t vdiv = static_cast<uint16_t>(n / kGridStepSlots[idx] + 1);              // 17 / 13 / 13
  const uint16_t minor = static_cast<uint16_t>((n / kLabelSegments) / kGridStepSlots[idx]); // 4 / 3 / 3
  for (lv_obj_t *c : s_chart) {
    lv_chart_set_div_line_count(c, kHDivLines, vdiv);
  }
  lv_chart_set_axis_tick(s_chart[kCharts - 1], LV_CHART_AXIS_PRIMARY_X, 6, 3, kLabelSegments + 1,
                         minor, true, kXTickDrawSize);
}

// Writes the series, reduced for window w, into the points of the chart, in
// the words of LVGL: "no data" becomes LV_CHART_POINT_NONE, where the trace
// is cut instead of joining two readings with a straight that would mean a
// continuity that was not there. A valid value can never be NONE: it is
// clipped one below.
void fill_series(lv_chart_series_t *ser, int series, const TrendWindow &w)
{
  int16_t *y       = static_cast<int16_t *>(ser->y_points);
  ser->start_point = 0;
  trend_decimate(&s_model->store, series, &w, y);
  for (int i = 0; i < TREND_CHART_POINTS; i++) {
    if (y[i] == TREND_NO_DATA) {
      y[i] = static_cast<int16_t>(LV_CHART_POINT_NONE);
    } else if (y[i] >= static_cast<int16_t>(LV_CHART_POINT_NONE)) {
      y[i] = static_cast<int16_t>(LV_CHART_POINT_NONE - 1);
    }
  }
}

// Redraws the series from the ring, reduced to TREND_CHART_POINTS points
// (the minimum and the maximum of each of 721 buckets). The X axis is always
// the whole window and the data stay against the right edge: a unit just
// switched on shows the window empty with ten minutes of trace at the right,
// and with the link down for a while the trace moves to the left with time
// instead of staying at the edge as if it were current.
void redraw(int64_t now_slot)
{
  if (s_model == nullptr) {
    return;
  }
  const int64_t t0    = esp_timer_get_time();
  const int idx       = window_idx();
  const TrendWindow w = trend_window_plan(now_slot, idx);
  s_drawn_slot        = now_slot;
  s_draw_now          = now_slot;
  s_draw_start        = w.startSlot;
  s_draw_total        = w.totalSlots;
  apply_axis(idx);
  for (int c = 0; c < kCharts; c++) {
    fill_series(s_ser_meas[c], kMeasSeries[c], w);
    fill_series(s_ser_sp[c], kSpSeries[c], w);
  }
  for (lv_obj_t *c : s_chart) {
    lv_chart_refresh(c);
  }
  s_redraw_us = static_cast<uint32_t>(esp_timer_get_time() - t0);
  if (s_redraw_us > s_redraw_max_us) {
    s_redraw_max_us = s_redraw_us;
  }
  s_redraws++;
}

void close_cb(lv_event_t *)
{
  close_view();
}

void window_cb(lv_event_t *e)
{
  if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
    s_need_redraw = true; // at the next refresh, which knows the time
  }
}

void make_chart(int i)
{
  const bool hum   = i == kCharts - 1;
  lv_obj_t *chart  = lv_chart_create(s_card.content);
  const lv_color_t color = lv_color_hex(kColorMeas[i]);
  lv_obj_set_size(chart, kChartW, kChartH);
  lv_obj_set_pos(chart, kChartX, kChartY[i]);
  lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
  lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_Y, (hum ? kHumMin : kTempMin) * kYScale,
                     (hum ? kHumMax : kTempMax) * kYScale);
  // The look of the charts of the current display (ui_apply_sparkline_style):
  // a faint panel and no border.
  lv_obj_set_style_bg_color(chart, lv_color_hex(0x000000), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(chart, 20, LV_PART_MAIN);
  lv_obj_set_style_radius(chart, 10, LV_PART_MAIN);
  lv_obj_set_style_border_side(chart, LV_BORDER_SIDE_NONE, LV_PART_MAIN);
  lv_obj_set_style_pad_all(chart, 2, LV_PART_MAIN);
  lv_obj_set_style_pad_left(chart, 30, LV_PART_MAIN);
  // A grid that is seen on the white card; the vertical lines set their
  // opacity one by one in on_draw_part.
  lv_obj_set_style_line_color(chart, lv_color_hex(0x404040), LV_PART_MAIN);
  lv_obj_set_style_line_opa(chart, LV_OPA_30, LV_PART_MAIN);
  lv_obj_set_style_text_color(chart, lv_color_hex(0x808080), LV_PART_TICKS);
  lv_obj_set_style_text_font(chart, &lv_font_montserrat_14, LV_PART_TICKS);
  lv_obj_set_style_pad_left(chart, 6, LV_PART_TICKS);   // tick to number
  lv_obj_set_style_pad_bottom(chart, 3, LV_PART_TICKS); // tick to hour
  lv_chart_set_axis_tick(chart, LV_CHART_AXIS_PRIMARY_Y, 2, 1, 3, 1, true, 34);
  lv_obj_add_event_cb(chart, on_draw_part, LV_EVENT_DRAW_PART_BEGIN, nullptr);
  lv_obj_add_event_cb(chart, on_draw_post, LV_EVENT_DRAW_POST_END, nullptr);
  // Fixed geometry: 721 buckets of (minimum, maximum) for the three windows,
  // set before the series are added, which take their points at this size
  // (from the memory of LVGL, which is in PSRAM: lv_conf.h).
  lv_chart_set_point_count(chart, static_cast<uint16_t>(TREND_CHART_POINTS));
  s_ser_sp[i]   = lv_chart_add_series(chart, lv_color_hex(kColorSetpoint), LV_CHART_AXIS_PRIMARY_Y);
  s_ser_meas[i] = lv_chart_add_series(chart, color, LV_CHART_AXIS_PRIMARY_Y);
  lv_chart_set_all_value(chart, s_ser_sp[i], LV_CHART_POINT_NONE);
  lv_chart_set_all_value(chart, s_ser_meas[i], LV_CHART_POINT_NONE);
  // The chart keeps the points, the grid and the axes; the traces are drawn
  // by draw_trace().
  lv_chart_hide_series(chart, s_ser_sp[i], true);
  lv_chart_hide_series(chart, s_ser_meas[i], true);
  s_chart[i] = chart;
}

enum class LegendGlyph { VerticalSolid, VerticalDashed, HorizontalLine };

// One entry of the legend: the stroke as it is seen on the chart (the marks
// are vertical, the set point horizontal) and its text.
lv_obj_t *make_legend_item(lv_obj_t *row, lv_color_t color, LegendGlyph glyph)
{
  lv_obj_t *item = lv_obj_create(row);
  lv_obj_remove_style_all(item);
  lv_obj_set_size(item, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(item, 5, 0);
  lv_obj_clear_flag(item, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t *sw = lv_obj_create(item);
  lv_obj_remove_style_all(sw);
  lv_obj_set_size(sw, 18, 14);
  lv_obj_clear_flag(sw, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  struct Seg {
    lv_coord_t x, y, w, h;
  };
  Seg segs[2] = {};
  int n       = 0;
  switch (glyph) {
    case LegendGlyph::VerticalSolid:
      segs[n++] = {7, 0, 3, 14};
      break;
    case LegendGlyph::VerticalDashed:
      segs[n++] = {7, 0, 3, 6};
      segs[n++] = {7, 8, 3, 6};
      break;
    case LegendGlyph::HorizontalLine:
      segs[n++] = {0, 6, 18, 3};
      break;
  }
  for (int i = 0; i < n; i++) {
    lv_obj_t *seg = lv_obj_create(sw);
    lv_obj_remove_style_all(seg);
    lv_obj_set_size(seg, segs[i].w, segs[i].h);
    lv_obj_set_pos(seg, segs[i].x, segs[i].y);
    lv_obj_set_style_bg_color(seg, color, 0);
    lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, 0);
    lv_obj_clear_flag(seg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  }
  return label(item, &lv_font_montserrat_14, lv_color_hex(0x333333), "");
}

// Empties the model and fills it with made-up curves ending now (bench).
void bench_fill(unsigned hours, int64_t now_slot)
{
  trend_store_clear(&s_model->store);
  trend_events_init(&s_model->events);
  const int64_t n     = static_cast<int64_t>(hours) * 360; // slots
  const int64_t first = now_slot - n + 1;
  // A triangle wave of the given period (slots) and amplitude (tenths).
  auto tri = [](int64_t i, int period, int amp) {
    const int p    = static_cast<int>(((i % period) + period) % period);
    const int half = period / 2;
    const int up   = p < half ? p : period - p;
    return static_cast<int16_t>(amp * (2 * up - half) / half);
  };
  for (int64_t slot = first; slot <= now_slot; slot++) {
    const int64_t i = slot - first;
    // Ten minutes without link a quarter of the way in: the store fills them
    // with "no data" when the next sample arrives.
    if (i >= n / 4 && i < n / 4 + 60) {
      continue;
    }
    TrendSample s      = trend_empty_sample();
    s.v[TREND_AIR]     = static_cast<int16_t>(330 + tri(i, 360, 15));
    s.v[TREND_SKIN]    = static_cast<int16_t>(365 + tri(i, 540, 6));
    s.v[TREND_HUM]     = static_cast<int16_t>(550 + tri(i, 720, 120));
    if (i >= n / 2) { // the control is switched on half way
      s.v[TREND_SP_AIR] = 335;
      s.v[TREND_SP_HUM] = 600;
    }
    trend_store_record(&s_model->store, slot, &s);
  }
  // A high alarm that comes and goes, a medium one and a low one still there.
  trend_events_add(&s_model->events, first + n * 5 / 8, 5, 2, true);
  trend_events_add(&s_model->events, first + n * 5 / 8 + 30, 5, 2, false);
  trend_events_add(&s_model->events, first + n * 3 / 4, 9, 1, true);
  trend_events_add(&s_model->events, first + n * 7 / 8, 16, 0, true);
}

void publish_status()
{
  TrendBenchStatus st = {};
  st.model            = s_model != nullptr;
  st.open             = is_open();
  st.window           = window_idx();
  st.clears           = s_clears;
  st.redraws          = s_redraws;
  st.redraw_us        = s_redraw_us;
  st.redraw_max_us    = s_redraw_max_us;
  for (int16_t &v : st.last) {
    v = TREND_NO_DATA;
  }
  if (s_model != nullptr) {
    st.synced      = s_model->clock.synced;
    st.count       = s_model->store.count;
    st.events      = s_model->events.count;
    st.newest_slot = trend_model_newest_slot(s_model);
    TrendSample last;
    if (trend_store_get(&s_model->store, st.newest_slot, &last)) {
      memcpy(st.last, last.v, sizeof(st.last));
    }
  }
  taskENTER_CRITICAL(&s_status_mux);
  s_status = st;
  taskEXIT_CRITICAL(&s_status_mux);
}

void alloc_model()
{
  static_assert(sizeof(TrendModel) % alignof(int16_t) == 0, "the ring goes right after the structure");
  const size_t ring  = trend_store_bytes(TREND_CAPACITY);
  const size_t total = sizeof(TrendModel) + ring;
  uint8_t *blk = static_cast<uint8_t *>(heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (blk == nullptr) {
    ESP_LOGE(TAG, "no PSRAM for the trend (%u B): it stays empty", static_cast<unsigned>(total));
    return;
  }
  s_model = reinterpret_cast<TrendModel *>(blk);
  trend_model_init(s_model, reinterpret_cast<int16_t *>(blk + sizeof(TrendModel)), TREND_CAPACITY);
}

void refresh_texts(const UiFrame &frame)
{
  uiSetText(s_title, UiRoot_Text(STR_TREND));
  // The air temperature of now stays in view on every screen that covers the
  // main one (IEC 60601-2-19 201.12.1.105): it is the label of its chart.
  char air[24];
  airText(&frame, air, sizeof(air));
  uiSetText(s_chart_label[0], air);
  uiSetText(s_chart_label[1], UiRoot_Text(STR_SKIN));
  uiSetText(s_chart_label[2], UiRoot_Text(STR_HUMIDITY));
  uiSetText(s_leg_raised, UiRoot_Text(STR_TREND_LEG_RAISED));
  uiSetText(s_leg_cleared, UiRoot_Text(STR_TREND_LEG_CLEARED));
  uiSetText(s_leg_setpoint, UiRoot_Text(STR_TREND_LEG_SETPOINT));
  uiSetHidden(s_utc, !(s_model != nullptr && s_model->clock.synced && !s_tz_known));
}

} // namespace

void TrendDialog_Create(lv_obj_t *screen)
{
  alloc_model();

  s_card = cardCreate(screen);
  cardSize(s_card, kCardW, kCardH);
  lv_obj_t *c = s_card.content;

  s_title = label(c, &lv_font_montserrat_20, lv_color_hex(0x000000), "");
  lv_obj_align(s_title, LV_ALIGN_TOP_LEFT, 4, 6);

  lv_obj_t *close = button(c, 44, 44, red(), "X", close_cb);
  lv_obj_align(close, LV_ALIGN_TOP_RIGHT, 0, 0);

  s_window_dd = lv_dropdown_create(c);
  // "4 h" first: index 0 is what a dropdown shows by default. Same order as
  // trend_window_slots().
  lv_dropdown_set_options(s_window_dd, "4 h\n12 h\n24 h");
  lv_obj_set_width(s_window_dd, 110);
  lv_obj_align(s_window_dd, LV_ALIGN_TOP_RIGHT, -54, 2);
  lv_obj_add_event_cb(s_window_dd, window_cb, LV_EVENT_VALUE_CHANGED, nullptr);

  // Legend of the marks and the set point, between the title and the window.
  lv_obj_t *legend = lv_obj_create(c);
  lv_obj_remove_style_all(legend);
  lv_obj_set_size(legend, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(legend, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(legend, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(legend, 14, 0);
  lv_obj_clear_flag(legend, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(legend, LV_ALIGN_TOP_LEFT, 120, 10);
  s_leg_raised   = make_legend_item(legend, lv_color_hex(kColorMarkHigh), LegendGlyph::VerticalSolid);
  s_leg_cleared  = make_legend_item(legend, lv_color_hex(kColorMarkCleared), LegendGlyph::VerticalDashed);
  s_leg_setpoint = make_legend_item(legend, lv_color_hex(kColorSetpoint), LegendGlyph::HorizontalLine);

  for (int i = 0; i < kCharts; i++) {
    s_chart_label[i] = label(c, i == 0 ? &lv_font_montserrat_16 : &lv_font_montserrat_14,
                             lv_color_hex(0x000000), "");
    lv_obj_set_pos(s_chart_label[i], 14, kLabelY[i]);
    make_chart(i);
  }

  // Hours without a known zone are UTC, and the card says so.
  s_utc = label(c, &lv_font_montserrat_14, lv_color_hex(0x808080), "UTC");
  lv_obj_set_pos(s_utc, 4, kChartY[kCharts - 1] + kChartH + 6);
  lv_obj_add_flag(s_utc, LV_OBJ_FLAG_HIDDEN);

  apply_axis(window_idx());
}

void TrendDialog_Refresh(const UiFrame &frame)
{
  const DispLinkSnapshot &snap = *frame.snap;
  s_can_open   = !must_yield(frame) && UiRoot_LockMode() == 0;
  s_tz_known   = snap.clock.time_known && snap.clock.board_time.tz_source != 0;
  s_tz_seconds = snap.clock.time_known ? static_cast<int32_t>(snap.clock.board_time.tz_quarters) * 900 : 0;

  int64_t now_slot = mono_ms() / TREND_SLOT_MS;
  int new_edges    = 0;
  if (s_model != nullptr) {
    const int64_t mono   = mono_ms();
    const uint32_t epoch = epoch_now(snap.clock);
    // The time goes into the model on every pass, view open or not: the first
    // one relabels what was stored.
    now_slot = trend_model_tick(s_model, mono, epoch);

    const uint32_t fill = s_fill_req.exchange(0);
    if (fill != 0) {
      bench_fill(fill, now_slot);
      s_need_redraw = true;
    }

    // Another baby takes charge: none of what was recorded is theirs. The
    // same one back after a pause keeps it (DispTrendFeed::babyChanged).
    if (s_feed.babyChanged(frame.state_live, snap.state.activeSeq)) {
      trend_store_clear(&s_model->store);
      trend_events_init(&s_model->events);
      s_clears++;
      s_need_redraw = true;
      // Nor is what is on disk: the files go too (DIF-145).
      TrendPersist_NoteBabyChange();
    }
    if (s_persist_redraw) {
      s_persist_redraw = false;
      s_need_redraw    = true;
    }

    DispTrendEdge edges[ALARM_COUNT];
    new_edges = s_feed.alarmEdges(frame.state_live, snap.state.alarmBitmask, edges, ALARM_COUNT);
    for (int i = 0; i < new_edges; i++) {
      const int id = edges[i].id;
      // The priority the board gave in its CTRL,ALM; before that line is
      // seen, the one of the shared table.
      int priority = ALARM_PRIORITY_HIGH;
      if (id > 0 && id < ALARM_COUNT) {
        priority = snap.alarms.known[id] ? snap.alarms.by_id[id].priority
                                         : static_cast<int>(alarm_priority(static_cast<AlarmId>(id)));
      }
      trend_model_edge(s_model, mono, static_cast<uint8_t>(id), static_cast<uint8_t>(priority),
                       edges[i].raised);
    }

    // One sample per slot: the first telemetry of each 10 s rules. With the
    // telemetry not current nothing is recorded, and the store fills the gap
    // with "no data" when it is back.
    if (frame.tel_live) {
      const TrendSample sample = dispTrendSample(true, snap.tel, frame.state_live, snap.state);
      if (trend_model_record(s_model, mono, epoch, &sample)) {
        s_need_redraw = true;
      }
    }
  }

  // For the persistence. The owner of the content is the last baby seen in
  // charge (DispTrendFeed empties the trend whenever that changes); the files
  // on disk are checked against the first current state after the start.
  s_persist_in.model = s_model;
  if (frame.state_live) {
    if (!s_persist_in.state_seen) {
      s_persist_in.state_seen = true;
      s_persist_in.first_seq  = snap.state.activeSeq;
    }
    if (snap.state.activeSeq != 0) {
      s_persist_in.owner = snap.state.activeSeq;
    }
  }
  // Any alarm present or latched, or no current state of the board (link down
  // or not yet seen): no flash I/O.
  s_persist_in.io_allowed = trend_io_allowed(
      snap.state.alarmBitmask != 0 || snap.state.latchedBitmask != 0, !frame.state_live);
  // Lock entry: a dump if the last one is at least 20 min old (as the current
  // display, TelemetryHistory_NoteLockEntered).
  const int lock_mode = UiRoot_LockMode();
  if (lock_mode != 0 && s_prev_lock_mode == 0) {
    TrendPersist_RequestDumpOnLock();
  }
  s_prev_lock_mode = lock_mode;

  if (is_open()) {
    if (must_yield(frame)) {
      close_view();
    } else {
      refresh_texts(frame);
      // The axis moves on with the clock even with no telemetry: one redraw
      // per slot. A new mark, a new sample or another window redraw at once.
      if (new_edges > 0 || s_need_redraw || now_slot != s_drawn_slot) {
        s_need_redraw = false;
        redraw(now_slot);
      }
    }
  } else {
    s_need_redraw = false; // drawn whole when it opens
  }
  publish_status();
}

void TrendDialog_Open(void)
{
  if (s_card.overlay == nullptr || is_open() || !s_can_open) {
    return;
  }
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  s_need_redraw = true; // the next refresh draws it with the time of then
  s_drawn_slot  = -1;
  lv_obj_clear_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_card.overlay);
}

void TrendDialog_Close(void)
{
  if (is_open()) {
    close_view();
  }
}

bool TrendDialog_IsOpen(void)
{
  return is_open();
}

bool TrendDialog_CanOpen(void)
{
  return s_can_open;
}

void TrendDialog_BenchStatus(TrendBenchStatus *out)
{
  taskENTER_CRITICAL(&s_status_mux);
  *out = s_status;
  taskEXIT_CRITICAL(&s_status_mux);
}

bool TrendDialog_BenchFill(unsigned hours)
{
  if (hours < 1 || hours > 24) {
    return false;
  }
  s_fill_req.store(hours);
  return true;
}

TrendPersistInput TrendDialog_PersistInput(void)
{
  return s_persist_in;
}

void TrendDialog_NoteRestored(void)
{
  s_persist_redraw = true;
}
