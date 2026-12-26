#include "debug/hmi_state.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "drivers/gt911.h"
#include "drivers/lcd_panel.h"
#include "drivers/stc8.h"
#include "protocol/CommTask.h"
#include "system/disp_fs.h"
#include "system/trend_persist.h"
#include "tasks/UITask.h"
#include "ui/trend_dialog.h"
#include "ui/ui_root.h"
// After ui_root.h: it reads protocol.h, and control_types.h must come before.
#include "system/settings_store.h"

namespace {

const char *b(bool v)
{
  return v ? "true" : "false";
}

const char *cmdStatusName(DispCommandSender::Status s)
{
  switch (s) {
  case DispCommandSender::Status::Idle:
    return "idle";
  case DispCommandSender::Status::Pending:
    return "pending";
  case DispCommandSender::Status::Confirmed:
    return "confirmed";
  case DispCommandSender::Status::Failed:
    return "failed";
  }
  return "?";
}

// Lowest free stack a task has had, in bytes (ESP-IDF counts the stack in
// bytes). -1 when there is no task of that name.
long stackFree(const char *name)
{
  TaskHandle_t task = xTaskGetHandle(name);
  return (task != nullptr) ? static_cast<long>(uxTaskGetStackHighWaterMark(task)) : -1L;
}

unsigned long ul(uint32_t v)
{
  return static_cast<unsigned long>(v);
}

} // namespace

size_t hmiStateJson(char *buf, size_t len)
{
  // The snapshot is several kB: taken from PSRAM for the request and given
  // back, not kept in internal RAM for a development aid.
  auto *link = static_cast<DispLinkSnapshot *>(
      heap_caps_malloc(sizeof(DispLinkSnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (link == nullptr) {
    return 0;
  }
  Communication_Snapshot(link);
  const UiStatus ui      = UI_Status();
  const Gt911Stats touch = gt911Stats();

  // The version of the board is the only text that comes from outside.
  char fw[sizeof(link->state.fwVersion)];
  size_t i = 0;
  for (; i + 1 < sizeof(fw) && link->state.fwVersion[i] != '\0'; i++) {
    const char c = link->state.fwVersion[i];
    fw[i]        = (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') ? c : '?';
  }
  fw[i] = '\0';

  // Which alarms have their texts; the texts themselves are not reported.
  uint32_t texts_known = 0;
  for (int id = 0; id < ALARM_COUNT; id++) {
    if (link->alarms.known[id]) {
      texts_known |= 1u << id;
    }
  }

  SettingsStoreStatus store = {};
  SettingsStore_Status(&store);
  const DispSettings settings = SettingsStore_Get();
  uint32_t v_lang = 0, v_hum = 0, v_frc = 0, v_svc = 0, v_tz = 0, v_dark = 0;
  const char *t_lang = SettingsStore_KeyType(kDispKeyLang, &v_lang);
  const char *t_hum  = SettingsStore_KeyType(kDispKeyHumEn, &v_hum);
  const char *t_frc  = SettingsStore_KeyType(kDispKeyHumEnForced, &v_frc);
  const char *t_svc  = SettingsStore_KeyType(kDispKeySvcEn, &v_svc);
  const char *t_tz   = SettingsStore_KeyType(kDispKeyRtcTz, &v_tz);
  const char *t_dark = SettingsStore_KeyType("dark_mode", &v_dark);

  long svc_h[SVC_COUNT], svc_t[SVC_COUNT];
  for (uint8_t i = 0; i < SVC_COUNT; i++) {
    uint32_t h = 0, t = 0;
    const bool known = link->service.get(i, &h, &t);
    svc_h[i]         = known ? static_cast<long>(h) : -1;
    svc_t[i]         = known ? static_cast<long>(t) : -1;
  }

  // Nothing personal here: no alarm texts, no baby (activeSeq is left out),
  // no line of the board.
  const DispState &st     = link->state;
  const BoardLinkCounters &c = link->counters;
  const int n = snprintf(
      buf, len,
      ",\"hmi\":{\"ui\":{\"panel\":%s,\"backlight\":%s,\"touch\":%s,\"bounce_lines\":%d,"
      "\"lock\":%d,\"wizard\":%d,\"exit\":%d,\"loops\":%lu,\"refr\":{\"count\":%lu,\"last_ms\":%lu,\"last_px\":%lu,"
      "\"max_ms\":%lu,\"max_px\":%lu,\"sum_ms\":%lu,\"sum_kpx\":%lu,\"flush_us\":%lu}},"
      "\"touch\":{\"read_fail\":%u,\"presses\":%u,\"x\":%u,\"y\":%u},"
      "\"link\":{\"alive\":%s,\"lost\":%s,\"silence_ms\":%lu,\"state_known\":%s,"
      "\"state_age_ms\":%lu,\"tel_known\":%s,\"tel_age_ms\":%lu,\"duty_known\":%s,\"net_known\":%s,\"net\":%d,"
      "\"rx_lines\":%lu,\"rx_too_long\":%lu,\"rx_malformed\":%lu,\"rx_ignored\":%lu,"
      "\"rx_noise\":%lu,\"tx_commands\":%lu,\"tx_heartbeats\":%lu,\"uart_overflows\":%lu,"
      "\"cmd_status\":\"%s\",\"cmd_kind\":%d,\"buzzer_paused\":%s,\"buzzer_pause_left_ms\":%lu},"
      "\"tel\":{\"air_valid\":%s,\"air\":%.1f,\"skin_valid\":%s,\"skin\":%.1f,\"hum_valid\":%s,"
      "\"hum\":%d},"
      "\"duty\":{\"heater\":%d,\"humidifier\":%d},"
      "\"spo2\":{\"probe_known\":%s,\"probe\":%d,\"probe_age_ms\":%lu,\"vit_known\":%s,"
      "\"vit_age_ms\":%lu,\"hr\":%d,\"spo2\":%d,\"pi\":%.2f,\"rx_ppg\":%lu,\"ppg_dropped\":%lu},"
      "\"state\":{\"fields\":%d,\"actuation\":%d,\"mode\":%d,\"skin_en\":%d,\"set_air\":%.2f,\"set_skin\":%.2f,"
      "\"set_hum\":%.0f,\"photo\":%d,\"photo_left\":%.2f,\"serial\":%ld,\"hw\":%d,\"fw\":\"%s\","
      "\"language\":%d,\"skin_probe\":%d,\"alarm_count\":%d,\"alarm_mask\":%lu,"
      "\"silenced_mask\":%lu,\"latched_mask\":%lu,\"silence_left_s\":%d,\"alarm_test\":%d,"
      "\"alarm_texts_mask\":%lu},"
      "\"clock\":{\"rtc_epoch_boot\":%lu,\"seeds_sent\":%lu,\"time_known\":%s,"
      "\"board_epoch\":%lu,\"board_src\":%d,\"tzq\":%d,\"tzsrc\":%d,\"age_ms\":%lu},"
      "\"sys\":{\"stc8_failures\":%u,\"internal_free\":%u,\"internal_largest\":%d,"
      "\"stack_free_comm\":%ld,\"stack_free_ui\":%ld,\"stack_free_store\":%ld},"
      // Stage D6: what the display holds in NVS, as RAM has it and as the
      // flash has it (type and value of each key: "-" when missing).
      "\"store\":{\"nvs_ok\":%s,\"lang\":%u,\"hum_en\":%d,\"svc_en\":%d,\"load_writes\":%d,"
      "\"load_errors\":%d,\"writes\":%lu,\"failures\":%lu,\"rtc_writes\":%lu,\"rtc_errors\":%lu,"
      "\"max_write_ms\":%lu,\"time_req\":%d,\"tx_language\":%lu,"
      "\"nvs\":{\"lang\":[\"%s\",%lu],\"hum_en\":[\"%s\",%lu],\"hum_en_frc\":[\"%s\",%lu],"
      "\"svc_en\":[\"%s\",%lu],\"rtc_tz\":[\"%s\",%lu],\"dark_mode\":[\"%s\",%lu]}},"
      // Stage D6: service by hours of use (hours and threshold per actuator,
      // -1 for one the board said nothing of).
      "\"service\":{\"open\":%d,\"due\":%lu,\"done\":%d,\"hours\":[%ld,%ld,%ld,%ld],"
      "\"thr\":[%ld,%ld,%ld,%ld]}",
      // ui, touch
      b(ui.panel_ok), b(ui.backlight_ok), b(ui.touch_ok), ui.bounce_lines, UiRoot_LockMode(),
      UiRoot_WizardStep(), UiRoot_ExitOpen(),
      ul(UI_LoopCount()),
      ul(ui.refr_count), ul(ui.refr_last_ms), ul(ui.refr_last_px), ul(ui.refr_max_ms),
      ul(ui.refr_max_px), ul(ui.refr_sum_ms), ul(ui.refr_sum_kpx), ul(ui.flush_sum_us),
      static_cast<unsigned>(touch.read_failures), static_cast<unsigned>(touch.press_events),
      static_cast<unsigned>(touch.last_x), static_cast<unsigned>(touch.last_y),
      // link
      b(link->alive), b(link->lost), ul(link->silence_ms), b(link->state_known),
      ul(link->state_age_ms), b(link->tel_known), ul(link->tel_age_ms), b(link->duty_known),
      b(link->net_known), static_cast<int>(link->net_modem),
      ul(c.rx_lines), ul(c.rx_too_long), ul(c.rx_malformed), ul(c.rx_ignored), ul(c.rx_noise),
      ul(c.tx_commands), ul(c.tx_heartbeats), ul(c.uart_overflows), cmdStatusName(link->cmd_status),
      static_cast<int>(link->cmd_intent.kind), b(link->buzzer_paused),
      ul(link->buzzer_pause_left_ms),
      // tel
      b(link->tel.air_valid), link->tel.air_valid ? static_cast<double>(link->tel.air_c) : 0.0,
      b(link->tel.skin_valid), link->tel.skin_valid ? static_cast<double>(link->tel.skin_c) : 0.0,
      b(link->tel.hum_valid), link->tel.hum_valid ? link->tel.hum_pct : 0,
      // duty
      link->duty.heater, link->duty.humidifier,
      // spo2 (NaN pi as -1: JSON has no NaN)
      b(link->probe_known), link->probe, ul(link->probe_age_ms), b(link->vit_known),
      ul(link->vit_age_ms), link->vit.hr, link->vit.spo2,
      std::isnan(link->vit.pi) ? -1.0 : static_cast<double>(link->vit.pi), ul(c.rx_ppg),
      ul(link->ppg_dropped),
      // state
      st.fields, st.actuation, st.controlMode, st.skinModeEnabled, st.airSetpoint, st.skinSetpoint,
      st.humiditySetpoint, st.phototherapy, st.photoTimeRemaining, st.serialNumber, st.hwNumber,
      fw, st.language, st.skinProbeState, st.alarmCount, ul(st.alarmBitmask),
      ul(st.silencedBitmask), ul(st.latchedBitmask), st.silenceLeftS, st.alarmTest,
      ul(texts_known),
      // clock
      ul(link->clock.rtc_epoch_boot), ul(link->clock.seeds_sent), b(link->clock.time_known),
      ul(link->clock.board_time.epoch), link->clock.board_time.time_source,
      link->clock.board_time.tz_quarters, link->clock.board_time.tz_source,
      ul(link->clock.board_time_age_ms),
      // sys
      // The largest free block is not measured while the panel runs (-1):
      // the heap would be walked with the interrupts off (incunest_dc_mem.h).
      stc8Failures(), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), -1,
      stackFree("comm"), stackFree("ui"), stackFree("store"),
      // store
      b(store.nvs_ok), static_cast<unsigned>(settings.language), settings.humidity_enabled ? 1 : 0,
      settings.service_reminder ? 1 : 0, store.load_writes, store.load_errors, ul(store.writes),
      ul(store.failures), ul(store.rtc_writes), ul(store.rtc_errors), ul(store.max_write_ms),
      static_cast<int>(link->time_req), ul(c.tx_language),
      t_lang, ul(v_lang), t_hum, ul(v_hum), t_frc, ul(v_frc), t_svc, ul(v_svc), t_tz, ul(v_tz),
      t_dark, ul(v_dark),
      // service
      UiRoot_ServiceOpen(), ul(link->service.dueMask()), static_cast<int>(link->service.done()),
      svc_h[0], svc_h[1], svc_h[2], svc_h[3], svc_t[0], svc_t[1], svc_t[2], svc_t[3]);
  heap_caps_free(link);
  if (n <= 0 || static_cast<size_t>(n) >= len) {
    return 0;
  }

  // Stage D7: the 24 h trend (no value of the curves but the newest sample,
  // which /debug/state already shows as telemetry).
  TrendBenchStatus tr = {};
  TrendDialog_BenchStatus(&tr);
  const int m = snprintf(
      buf + n, len - static_cast<size_t>(n),
      ",\"trend\":{\"model\":%s,\"open\":%s,\"synced\":%s,\"count\":%ld,\"events\":%ld,"
      "\"window\":%ld,\"newest_slot\":%lld,\"last\":[%d,%d,%d,%d,%d,%d],\"clears\":%lu,"
      "\"redraws\":%lu,\"redraw_us\":%lu,\"redraw_max_us\":%lu}}",
      b(tr.model), b(tr.open), b(tr.synced), static_cast<long>(tr.count), static_cast<long>(tr.events),
      static_cast<long>(tr.window), static_cast<long long>(tr.newest_slot), tr.last[0], tr.last[1],
      tr.last[2], tr.last[3], tr.last[4], tr.last[5], ul(tr.clears), ul(tr.redraws), ul(tr.redraw_us),
      ul(tr.redraw_max_us));
  if (m <= 0 || static_cast<size_t>(n + m) >= len) {
    return 0;
  }

  // Stage D7b: the filesystem of the display and the persistence of the
  // trend (system/trend_persist.h). Over the closing brace of "hmi".
  static const char *const kFsStates[] = {"unmounted", "mounted", "needs_format", "formatting",
                                          "failed"};
  TrendPersistStatus ps = {};
  TrendPersist_Status(&ps);
  const char *fs_state = ps.fs_state < sizeof(kFsStates) / sizeof(kFsStates[0])
                             ? kFsStates[ps.fs_state]
                             : "?";
  const int f = snprintf(
      buf + n + m - 1, len - static_cast<size_t>(n + m - 1),
      ",\"fs\":{\"state\":\"%s\",\"total\":%ld,\"used\":%ld},"
      "\"persist\":{\"phase\":\"%s\",\"io\":%s,\"restore_done\":%s,\"restored\":%s,"
      "\"restored_slots\":%ld,\"restored_events\":%ld,\"dumps\":%lu,\"appends\":%lu,"
      "\"snapshots\":%lu,\"failures\":%lu,\"aborts\":%lu,\"last\":\"%s\",\"last_bytes\":%lu,"
      "\"last_ms\":%lu,\"jnl_records\":%ld,\"baby_purges\":%lu,\"owner_purges\":%lu,"
      "\"purge_pending\":%s,\"rejected_pending\":%s}}",
      fs_state, ps.fs_info ? static_cast<long>(ps.fs_total) : -1L,
      ps.fs_info ? static_cast<long>(ps.fs_used) : -1L, ps.phase, b(ps.io_allowed),
      b(ps.restore_done), b(ps.restored), static_cast<long>(ps.restored_slots),
      static_cast<long>(ps.restored_events), ul(ps.dumps), ul(ps.appends), ul(ps.snapshots),
      ul(ps.failures), ul(ps.aborts), TrendPersist_LastName(ps.last), ul(ps.last_bytes),
      ul(ps.last_ms), static_cast<long>(ps.jnl_records), ul(ps.baby_purges), ul(ps.owner_purges),
      b(ps.purge_pending), b(ps.rejected_pending));
  if (f <= 0 || static_cast<size_t>(n + m - 1 + f) >= len) {
    return 0;
  }
  const int nm = n + m - 1 + f; // what is written so far, the closing brace included

  // The net that keeps the picture of the panel in its place.
  const LcdSyncStatus ls = lcdPanelSyncStatus();
  const int k = snprintf(
      buf + nm - 1, len - static_cast<size_t>(nm - 1),
      ",\"lcd\":{\"frames\":%lu,\"done\":%lu,\"late\":%lu,\"worst_late_us\":%lu,"
      "\"restarts\":%lu,\"requests\":%lu,\"mismatches\":%lu,\"skipped\":%lu,"
      "\"ref_resets\":%lu,\"shifted\":%lu,\"hards\":%lu,\"gap_us\":%lu,\"gap_ref_us\":%lu,"
      "\"pending\":%d,\"trace\":[",
      ul(ls.frames), ul(ls.done), ul(ls.late), ul(ls.worst_late_us), ul(ls.restarts), ul(ls.requests),
      ul(ls.mismatches), ul(ls.skipped), ul(ls.ref_resets), ul(ls.shifted), ul(ls.hards),
      ul(ls.gap_us), ul(ls.gap_ref_us), ls.pending ? 1 : 0);
  if (k <= 0 || static_cast<size_t>(nm - 1 + k) >= len) {
    return 0;
  }
  // The last VSYNC interrupts: microseconds off one frame, "r" after the
  // ones the transfer was restarted in (as text: it is a JSON string list);
  // and, in "gap", the gap of each of those frames (disp_lcd_sync.h).
  size_t at = static_cast<size_t>(nm - 1 + k);
  static int16_t trace_d[kLcdTraceLen];
  static uint8_t trace_r[kLcdTraceLen];
  static uint16_t trace_g[kLcdTraceLen];
  const int tn = lcdPanelTrace(trace_d, trace_r, trace_g, kLcdTraceLen);
  for (int i = 0; i < tn; i++) {
    const int w = snprintf(buf + at, len - at, "%s\"%d%s\"", i == 0 ? "" : ",", trace_d[i],
                           trace_r[i] ? "r" : "");
    if (w <= 0 || at + static_cast<size_t>(w) + 4 >= len) {
      return 0;
    }
    at += static_cast<size_t>(w);
  }
  {
    const int w = snprintf(buf + at, len - at, "],\"gap\":[");
    if (w <= 0 || at + static_cast<size_t>(w) + 4 >= len) {
      return 0;
    }
    at += static_cast<size_t>(w);
  }
  for (int i = 0; i < tn; i++) {
    const int w = snprintf(buf + at, len - at, "%s%u", i == 0 ? "" : ",", trace_g[i]);
    if (w <= 0 || at + static_cast<size_t>(w) + 4 >= len) {
      return 0;
    }
    at += static_cast<size_t>(w);
  }
  const int w = snprintf(buf + at, len - at, "]}}");
  if (w <= 0 || at + static_cast<size_t>(w) >= len) {
    return 0;
  }
  return at + static_cast<size_t>(w);
}
