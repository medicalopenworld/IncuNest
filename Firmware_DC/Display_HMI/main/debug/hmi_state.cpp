#include "debug/hmi_state.h"

#include <cstdio>

#include "drivers/gt911.h"
#include "protocol/CommTask.h"
#include "tasks/UITask.h"

size_t hmiStateJson(char *buf, size_t len)
{
  const BoardLinkStatus link = Communication_Status();
  const UiStatus ui          = UI_Status();
  const Gt911Stats touch     = gt911Stats();

  // The version of the board is the only text that comes from outside.
  char fw[sizeof(link.state.fwVer)];
  size_t i = 0;
  for (; i + 1 < sizeof(fw) && link.state.fwVer[i] != '\0'; i++) {
    const char c = link.state.fwVer[i];
    fw[i]        = (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') ? c : '?';
  }
  fw[i] = '\0';

  const int n = snprintf(
      buf, len,
      ",\"hmi\":{\"ui\":{\"panel\":%s,\"backlight\":%s,\"touch\":%s,\"bounce_lines\":%d},"
      "\"touch\":{\"read_fail\":%u,\"presses\":%u,\"x\":%u,\"y\":%u},"
      "\"link\":{\"alive\":%s,\"state_known\":%s,\"tel_known\":%s,\"lines\":%u,\"malformed\":%u,"
      "\"ignored\":%u,\"noise\":%u},"
      "\"tel\":{\"air_valid\":%s,\"air\":%.1f,\"skin_valid\":%s,\"skin\":%.1f,\"hum_valid\":%s,"
      "\"hum\":%.0f},"
      "\"state\":{\"actuation\":%d,\"mode\":%d,\"set_air\":%.2f,\"set_skin\":%.2f,\"set_hum\":%.0f,"
      "\"photo\":%d,\"serial\":%d,\"hw\":%d,\"fw\":\"%s\",\"alarm_mask\":%u},"
      "\"clock\":{\"rtc_epoch_boot\":%lu,\"seeds_sent\":%u,\"board_epoch\":%lu,\"board_src\":%d,"
      "\"tzq\":%d,\"tzsrc\":%d}}",
      ui.panel_ok ? "true" : "false", ui.backlight_ok ? "true" : "false",
      ui.touch_ok ? "true" : "false", ui.bounce_lines, static_cast<unsigned>(touch.read_failures),
      static_cast<unsigned>(touch.press_events), static_cast<unsigned>(touch.last_x),
      static_cast<unsigned>(touch.last_y), link.alive ? "true" : "false",
      link.state_known ? "true" : "false", link.tel_known ? "true" : "false",
      static_cast<unsigned>(link.rx_lines), static_cast<unsigned>(link.rx_malformed),
      static_cast<unsigned>(link.rx_ignored), static_cast<unsigned>(link.rx_noise),
      link.tel.air_valid ? "true" : "false", link.tel.air_valid ? link.tel.air_c : 0.0,
      link.tel.skin_valid ? "true" : "false", link.tel.skin_valid ? link.tel.skin_c : 0.0,
      link.tel.humidity_valid ? "true" : "false",
      link.tel.humidity_valid ? link.tel.humidity_pct : 0.0, link.state.actuation,
      link.state.controlMode, link.state.desiredAirTemperature, link.state.desiredSkinTemperature,
      link.state.desiredHumidity, link.state.phototherapyMode, link.state.serialNumber,
      link.state.hwNum, fw, link.state.alarmBitmask,
      static_cast<unsigned long>(link.clock.rtc_epoch_boot),
      static_cast<unsigned>(link.clock.seeds_sent),
      static_cast<unsigned long>(link.clock.board_epoch), link.clock.board_time_src,
      link.clock.tz_quarters, link.clock.tz_source);
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}
