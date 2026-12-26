// What the unit tells ThingsBoard, pure part (E1.3, step 3).
#include <unity.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "alarm_ids.h"
#include "json_out.h"
#include "tb_telemetry.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

char g_out[2048];

bool has(const char *needle)
{
  return strstr(g_out, needle) != nullptr;
}

// A unit in standby with every measurement present.
TbPeriodicInput standby(void)
{
  TbPeriodicInput in = {};
  in.skin_c          = 36.456f;
  in.air_c           = 33.1f;
  in.air_redundant_c = 33.3f;
  in.ambient_c       = 24.0f;
  in.ambient_rh_pct  = 40.0f;
  in.humidity_pct    = 55.5f;
  in.system_a        = 0.21f;
  in.system_v        = 12.03f;
  in.v5_a            = 0.0f;
  in.v5_v            = 5.01f;
  in.desired_temperature_c = 36.5f;
  in.desired_humidity_pct  = 60;
  in.fan_a     = 0.12f;
  in.heater_a  = 2.5f;
  in.lamp_a    = 0.44f;
  in.fan_rpm   = 2499.6f;
  in.fan_pwm   = 128;
  in.standby_h = 10.25f;
  in.control_h = 3.5f;
  in.heater_h  = 2.0f;
  in.fan_h     = 3.75f;
  in.humidifier_h = 1.0f;
  in.photo_h      = 0.5f;
  return in;
}

size_t build(const TbPeriodicInput &in, TbTelemetryState *state)
{
  TbTelemetryState next;
  const size_t n = tbBuildTelemetry(in, *state, &next, g_out, sizeof(g_out));
  *state = next;
  return n;
}

} // namespace

// ---- The JSON writer ---------------------------------------------------------

void test_the_writer_makes_a_flat_object(void)
{
  char buf[96];
  JsonOut j(buf, sizeof(buf));
  j.number("t", 36.456f, 2);
  j.integer("n", -7);
  j.boolean("on", true);
  j.boolean("off", false);
  j.text("s", "AIR");
  TEST_ASSERT_EQUAL_UINT(5, j.members());
  const size_t n = j.finish();
  TEST_ASSERT_EQUAL_STRING("{\"t\":36.46,\"n\":-7,\"on\":true,\"off\":false,\"s\":\"AIR\"}", buf);
  TEST_ASSERT_EQUAL_UINT(strlen(buf), n);
}

void test_a_number_that_is_not_finite_is_left_out(void)
{
  char buf[64];
  JsonOut j(buf, sizeof(buf));
  j.number("a", NAN, 2);
  j.number("b", INFINITY, 2);
  j.number("c", 1.0f, 1);
  j.text("d", nullptr);
  j.finish();
  TEST_ASSERT_EQUAL_STRING("{\"c\":1.0}", buf);
}

void test_an_object_without_members_is_empty_braces(void)
{
  char buf[8];
  JsonOut j(buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT(2, j.finish());
  TEST_ASSERT_EQUAL_STRING("{}", buf);
}

void test_text_is_escaped(void)
{
  char buf[64];
  JsonOut j(buf, sizeof(buf));
  j.text("s", "a\"b\\c\nd");
  j.finish();
  TEST_ASSERT_EQUAL_STRING("{\"s\":\"a\\\"b\\\\c\\u000ad\"}", buf);
}

void test_a_member_that_does_not_fit_voids_the_object(void)
{
  // Every size from nothing to one short of the whole object: never a cut
  // message, never a write past the buffer.
  const char *whole = "{\"key\":12.50,\"flag\":true,\"s\":\"text\"}";
  const size_t need = strlen(whole) + 1;
  for (size_t len = 0; len <= need; len++) {
    char buf[64];
    memset(buf, 0x55, sizeof(buf));
    JsonOut j(buf, len);
    j.number("key", 12.5f, 2);
    j.boolean("flag", true);
    j.text("s", "text");
    const size_t n = j.finish();
    if (len < need) {
      TEST_ASSERT_EQUAL_UINT(0, n);
      TEST_ASSERT_TRUE(j.overflowed());
      if (len > 0) {
        TEST_ASSERT_EQUAL_CHAR('\0', buf[0]);
      }
    } else {
      TEST_ASSERT_EQUAL_STRING(whole, buf);
    }
    for (size_t i = len; i < sizeof(buf); i++) {
      TEST_ASSERT_EQUAL_HEX8(0x55, static_cast<unsigned char>(buf[i]));
    }
  }
}

// ---- The periodic message ----------------------------------------------------

void test_standby_sends_the_measurements_and_the_standby_keys(void)
{
  TbTelemetryState state;
  TEST_ASSERT_TRUE(build(standby(), &state) > 0);
  TEST_ASSERT_TRUE(has("\"Skin_temp\":36.46"));
  TEST_ASSERT_TRUE(has("\"Air_temp\":33.10"));
  TEST_ASSERT_TRUE(has("\"Air_temp_redundant\":33.30"));
  TEST_ASSERT_TRUE(has("\"Amb_temp\":24.00"));
  TEST_ASSERT_TRUE(has("\"Amb_humidity\":40.00"));
  TEST_ASSERT_TRUE(has("\"Humidity\":55.50"));
  TEST_ASSERT_TRUE(has("\"SYS_current\":0.21"));
  TEST_ASSERT_TRUE(has("\"SYS_voltage\":12.03"));
  TEST_ASSERT_TRUE(has("\"V5_voltage\":5.01"));
  TEST_ASSERT_TRUE(has("\"Control_active\":false"));
  TEST_ASSERT_TRUE(has("\"Standby_time\":10.25"));
  TEST_ASSERT_TRUE(has("\"Phototherapy_active\":false"));
  TEST_ASSERT_TRUE(has("\"Humidifier_active\":false"));
  // Nothing of a control that is off.
  TEST_ASSERT_FALSE(has("Temp_desired"));
  TEST_ASSERT_FALSE(has("Hum_desired"));
  TEST_ASSERT_FALSE(has("Heater_current"));
  TEST_ASSERT_FALSE(has("Control_mode"));
  TEST_ASSERT_FALSE(has("fan_rpm"));
  TEST_ASSERT_FALSE(has("Phototherapy_current"));
  TEST_ASSERT_FALSE(has("_alarm"));
  // A whole object.
  TEST_ASSERT_EQUAL_CHAR('{', g_out[0]);
  TEST_ASSERT_EQUAL_CHAR('}', g_out[strlen(g_out) - 1]);
}

void test_a_measurement_without_value_is_not_sent(void)
{
  TbPeriodicInput in = standby();
  in.skin_c          = NAN;
  in.air_redundant_c = NAN;
  in.ambient_rh_pct  = NAN; // the ambient pair goes together or not at all
  TbTelemetryState state;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_FALSE(has("Skin_temp"));
  TEST_ASSERT_FALSE(has("Air_temp_redundant"));
  TEST_ASSERT_FALSE(has("Amb_temp"));
  TEST_ASSERT_FALSE(has("Amb_humidity"));
  TEST_ASSERT_TRUE(has("\"Air_temp\":33.10"));
  TEST_ASSERT_FALSE(has("nan"));
  TEST_ASSERT_FALSE(has("null"));
}

void test_the_temperature_control_sends_its_keys_and_the_mode_once(void)
{
  TbPeriodicInput in     = standby();
  in.temperature_control = true;
  in.skin_mode           = true;
  in.fan_commanded       = true;
  TbTelemetryState state;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"Control_active\":true"));
  TEST_ASSERT_TRUE(has("\"Control_mode\":\"SKIN\""));
  TEST_ASSERT_TRUE(has("\"Temp_desired\":36.50"));
  TEST_ASSERT_TRUE(has("\"Heater_current\":2.50"));
  TEST_ASSERT_TRUE(has("\"Fan_current\":0.12"));
  TEST_ASSERT_TRUE(has("\"Control_active_time\":3.50"));
  TEST_ASSERT_TRUE(has("\"Heater_active_time\":2.00"));
  TEST_ASSERT_TRUE(has("\"Fan_active_time\":3.75"));
  TEST_ASSERT_TRUE(has("\"fan_rpm\":2500"));
  TEST_ASSERT_TRUE(has("\"fan_pwm\":128"));
  TEST_ASSERT_FALSE(has("Standby_time"));
  TEST_ASSERT_FALSE(has("Hum_desired"));
  // The next message: the same, without the mode.
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"Control_active\":true"));
  TEST_ASSERT_FALSE(has("Control_mode"));
  // Off and on again, now in air mode: the mode goes out again.
  in.temperature_control = false;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"Control_active\":false"));
  in.temperature_control = true;
  in.skin_mode           = false;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"Control_mode\":\"AIR\""));
}

void test_the_mode_goes_out_when_temperature_joins_a_running_humidity_control(void)
{
  TbPeriodicInput in  = standby();
  in.humidity_control = true;
  TbTelemetryState state;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"Control_active\":true"));
  TEST_ASSERT_TRUE(has("\"Humidifier_active\":true"));
  TEST_ASSERT_TRUE(has("\"Hum_desired\":60"));
  TEST_ASSERT_TRUE(has("\"Humidifier_voltage\":5.01"));
  TEST_ASSERT_TRUE(has("\"Humidifier_active_time\":1.00"));
  TEST_ASSERT_FALSE(has("Control_mode"));
  TEST_ASSERT_FALSE(has("Temp_desired"));
  in.temperature_control = true;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"Control_mode\":\"AIR\""));
}

void test_the_phototherapy_alone_is_not_a_control(void)
{
  TbPeriodicInput in = standby();
  in.phototherapy    = true;
  TbTelemetryState state;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"Phototherapy_active\":true"));
  TEST_ASSERT_TRUE(has("\"Phototherapy_current\":0.44"));
  TEST_ASSERT_TRUE(has("\"Phototherapy_active_time\":0.50"));
  TEST_ASSERT_TRUE(has("\"Control_active\":false"));
  TEST_ASSERT_TRUE(has("Standby_time"));
}

// ---- Alarms ------------------------------------------------------------------

void test_every_alarm_has_its_key(void)
{
  TEST_ASSERT_NULL(tbAlarmKey(ALARM_NONE));
  TEST_ASSERT_NULL(tbAlarmKey(ALARM_COUNT));
  for (unsigned id = ALARM_NONE + 1; id < ALARM_COUNT; id++) {
    const char *key = tbAlarmKey(id);
    TEST_ASSERT_NOT_NULL(key);
    TEST_ASSERT_NOT_NULL(strstr(key, "_alarm"));
    for (unsigned other = ALARM_NONE + 1; other < id; other++) {
      TEST_ASSERT_TRUE(strcmp(key, tbAlarmKey(other)) != 0);
    }
  }
  TEST_ASSERT_EQUAL_STRING("fan_alarm", tbAlarmKey(ALARM_FAN_FAILURE));
  TEST_ASSERT_EQUAL_STRING("mains_alarm", tbAlarmKey(ALARM_MAINS_INTERRUPTION));
}

void test_an_alarm_is_true_while_active_and_false_once_when_it_clears(void)
{
  TbPeriodicInput in = standby();
  TbTelemetryState state;
  in.alarms = (1u << ALARM_FAN_FAILURE) | (1u << ALARM_HMI_LINK_LOST);
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"fan_alarm\":true"));
  TEST_ASSERT_TRUE(has("\"hmi_link_alarm\":true"));
  TEST_ASSERT_FALSE(has("mains_alarm"));
  // Still active: still true, in every message.
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"fan_alarm\":true"));
  // One clears while the other stays: its false goes out at once.
  in.alarms = 1u << ALARM_HMI_LINK_LOST;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"fan_alarm\":false"));
  TEST_ASSERT_TRUE(has("\"hmi_link_alarm\":true"));
  // And only once.
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_FALSE(has("fan_alarm"));
  in.alarms = 0;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"hmi_link_alarm\":false"));
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_FALSE(has("_alarm"));
}

void test_a_message_that_was_not_delivered_does_not_lose_the_false(void)
{
  TbPeriodicInput in = standby();
  TbTelemetryState state;
  in.alarms = 1u << ALARM_FAN_FAILURE;
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  in.alarms = 0;
  // Built but not delivered: the caller keeps the old state.
  TbTelemetryState lost;
  TEST_ASSERT_TRUE(tbBuildTelemetry(in, state, &lost, g_out, sizeof(g_out)) > 0);
  TEST_ASSERT_TRUE(has("\"fan_alarm\":false"));
  // The next message carries the false again.
  TEST_ASSERT_TRUE(build(in, &state) > 0);
  TEST_ASSERT_TRUE(has("\"fan_alarm\":false"));
}

void test_a_message_that_does_not_fit_changes_nothing(void)
{
  TbPeriodicInput in     = standby();
  in.temperature_control = true;
  in.alarms              = 1u << ALARM_FAN_FAILURE;
  TbTelemetryState state;
  TbTelemetryState next;
  next.mode_posted     = true;
  next.alarms_reported = 0xffffffffu;
  char small[64];
  TEST_ASSERT_EQUAL_UINT(0, tbBuildTelemetry(in, state, &next, small, sizeof(small)));
  TEST_ASSERT_EQUAL_STRING("", small);
  TEST_ASSERT_FALSE(next.mode_posted);
  TEST_ASSERT_EQUAL_UINT32(0, next.alarms_reported);
}

void test_the_longest_message_fits_in_the_buffer_of_the_client(void)
{
  // Everything on, every alarm active, large values: the worst case must fit
  // in the 2 kB the client gives it, with room to spare.
  TbPeriodicInput in     = standby();
  in.temperature_control = true;
  in.humidity_control    = true;
  in.phototherapy        = true;
  in.fan_commanded       = true;
  in.alarms              = 0xffffffffu;
  in.skin_c = in.air_c = in.air_redundant_c = -123.456f;
  in.standby_h = in.control_h = in.heater_h = in.fan_h = 99999.99f;
  in.humidifier_h = in.photo_h = 99999.99f;
  in.fan_rpm = 99999.0f;
  in.cellular = true;
  in.csq      = 31;
  TbTelemetryState state;
  const size_t n = build(in, &state);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_TRUE(n < 1536);
}

// ---- The configuration message -----------------------------------------------

void test_the_configuration_says_who_the_unit_is(void)
{
  TbConfigInput in = {};
  in.serial        = 9001;
  in.reset_reason  = 1;
  in.hw_num        = 19;
  in.hw_revision   = 'A';
  in.fw_version    = "DC-0.1.0";
  in.free_heap     = 123456;
  in.min_free_heap = 100000;
  in.uptime_s      = 42;
  in.hmi_boot_count = 7;
  in.hmi_last_reset = -1;
  in.language       = 2;
  in.calibrated     = true;
  in.fan_has_feedback = true;
  TEST_ASSERT_TRUE(tbBuildConfig(in, g_out, sizeof(g_out)) > 0);
  TEST_ASSERT_TRUE(has("\"SN\":9001"));
  TEST_ASSERT_TRUE(has("\"RST_reason\":1"));
  TEST_ASSERT_TRUE(has("\"HW_num\":19"));
  TEST_ASSERT_TRUE(has("\"HW_revision\":\"A\""));
  TEST_ASSERT_TRUE(has("\"FW_version\":\"DC-0.1.0\""));
  TEST_ASSERT_TRUE(has("\"free_heap\":123456"));
  TEST_ASSERT_TRUE(has("\"uptime_s\":42"));
  TEST_ASSERT_TRUE(has("\"hmi_boot_count\":7"));
  TEST_ASSERT_FALSE(has("hmi_last_rst"));
  TEST_ASSERT_TRUE(has("\"fan_has_fb\":true"));
  TEST_ASSERT_TRUE(has("\"UI_language\":2"));
  TEST_ASSERT_TRUE(has("\"Calibrated_sensor\":true"));
  TEST_ASSERT_TRUE(has("\"GPRS_connection\":false"));
  TEST_ASSERT_TRUE(has("\"WIFI_connection\":true"));
}

// ---- When each message is due ------------------------------------------------

void test_nothing_is_due_without_a_connection(void)
{
  TbPublishSchedule s;
  TEST_ASSERT_FALSE(s.configDue());
  TEST_ASSERT_FALSE(s.telemetryDue(0));
  TEST_ASSERT_FALSE(s.telemetryDue(100000));
}

void test_a_connection_sends_the_configuration_and_then_every_five_seconds(void)
{
  TbPublishSchedule s;
  s.connected();
  TEST_ASSERT_TRUE(s.configDue());
  TEST_ASSERT_TRUE(s.telemetryDue(1000));
  s.configSent();
  s.telemetryTried(1000);
  TEST_ASSERT_FALSE(s.configDue());
  TEST_ASSERT_FALSE(s.telemetryDue(1000));
  TEST_ASSERT_FALSE(s.telemetryDue(5999));
  TEST_ASSERT_TRUE(s.telemetryDue(6000));
  // A drop: nothing is due; a new connection starts again.
  s.disconnected();
  TEST_ASSERT_FALSE(s.telemetryDue(60000));
  TEST_ASSERT_FALSE(s.configDue());
  s.connected();
  TEST_ASSERT_TRUE(s.configDue());
  TEST_ASSERT_TRUE(s.telemetryDue(60000));
}

void test_the_period_survives_the_wrap_of_the_clock(void)
{
  TbPublishSchedule s;
  s.connected();
  s.telemetryTried(0xfffffff0u);
  TEST_ASSERT_FALSE(s.telemetryDue(0xfffffff5u));
  TEST_ASSERT_FALSE(s.telemetryDue(0x00000010u)); // 32 ms later
  TEST_ASSERT_TRUE(s.telemetryDue(0x00001378u));  // 5000 ms later
}

void test_over_the_2g_the_messages_say_so(void)
{
  TbPeriodicInput in = standby();
  in.csq             = 22;
  TbTelemetryState state;
  build(in, &state);
  TEST_ASSERT_FALSE(has("\"CSQ\"")); // over WiFi it says nothing of the 2G
  in.cellular = true;
  build(in, &state);
  TEST_ASSERT_TRUE(has("\"CSQ\":22"));
  in.csq = 99; // the modem does not know
  build(in, &state);
  TEST_ASSERT_FALSE(has("\"CSQ\""));

  TbConfigInput c = {};
  c.hw_revision   = 'A';
  c.fw_version    = "DC-0.1.0";
  c.ccid          = "8900000000000000000";
  c.imei          = "";
  c.apn           = "apn";
  TEST_ASSERT_TRUE(tbBuildConfig(c, g_out, sizeof(g_out)) > 0);
  TEST_ASSERT_FALSE(has("\"CCID\""));
  c.cellular           = true;
  c.modem_power_cycles = 3;
  TEST_ASSERT_TRUE(tbBuildConfig(c, g_out, sizeof(g_out)) > 0);
  TEST_ASSERT_TRUE(has("\"CCID\":\"8900000000000000000\""));
  TEST_ASSERT_TRUE(has("\"APN\":\"apn\""));
  TEST_ASSERT_FALSE(has("\"IMEI\"")); // not known: not sent
  TEST_ASSERT_FALSE(has("\"COP\""));
  TEST_ASSERT_TRUE(has("\"GSM_power_cycles\":3"));
  TEST_ASSERT_TRUE(has("\"GPRS_connection\":true"));
  TEST_ASSERT_TRUE(has("\"WIFI_connection\":false"));
}

void test_the_wifi_wins_and_the_2g_waits_for_a_real_loss(void)
{
  TEST_ASSERT_TRUE(tbChoosePath(true, 0, true) == TbPath::Wifi);
  TEST_ASSERT_TRUE(tbChoosePath(true, 0, false) == TbPath::Wifi);
  TEST_ASSERT_TRUE(tbChoosePath(false, kTbWifiGoneMs - 1, true) == TbPath::None);
  TEST_ASSERT_TRUE(tbChoosePath(false, kTbWifiGoneMs, true) == TbPath::Cellular);
  TEST_ASSERT_TRUE(tbChoosePath(false, 0xffffffffu, false) == TbPath::None);
}

void test_the_period_over_the_2g_follows_what_the_unit_does(void)
{
  const TbCellularPeriods p = {60, 180, 3600};
  TEST_ASSERT_EQUAL_UINT32(5000, tbPeriodMs(TbPath::Wifi, false, false, p));
  TEST_ASSERT_EQUAL_UINT32(60000, tbPeriodMs(TbPath::Cellular, true, true, p));
  TEST_ASSERT_EQUAL_UINT32(180000, tbPeriodMs(TbPath::Cellular, false, true, p));
  TEST_ASSERT_EQUAL_UINT32(3600000, tbPeriodMs(TbPath::Cellular, false, false, p));
  // A therapy that starts one minute into the hour of standby goes out at once.
  TbPublishSchedule s;
  s.connected();
  s.telemetryTried(1000);
  TEST_ASSERT_FALSE(s.telemetryDue(61000, 3600000));
  TEST_ASSERT_TRUE(s.telemetryDue(61000, 60000));
}

void test_the_retries_over_the_2g_get_slower(void)
{
  TEST_ASSERT_EQUAL_UINT32(30000, tbRetryMs(TbPath::Wifi, 1));
  TEST_ASSERT_EQUAL_UINT32(30000, tbRetryMs(TbPath::Wifi, 100));
  TEST_ASSERT_EQUAL_UINT32(30000, tbRetryMs(TbPath::Cellular, 0));
  TEST_ASSERT_EQUAL_UINT32(30000, tbRetryMs(TbPath::Cellular, 1));
  TEST_ASSERT_EQUAL_UINT32(60000, tbRetryMs(TbPath::Cellular, 2));
  TEST_ASSERT_EQUAL_UINT32(960000, tbRetryMs(TbPath::Cellular, 6));
  TEST_ASSERT_EQUAL_UINT32(960000, tbRetryMs(TbPath::Cellular, 0xffffffffu));
}

void test_a_new_connection_says_again_what_may_have_been_lost(void)
{
  TbPeriodicInput in = standby();
  TbTelemetryState state;
  TbTelemetryState next;
  char msg[2048];
  in.temperature_control = true;
  in.alarms              = 1u << 3;
  TEST_ASSERT_TRUE(tbBuildTelemetry(in, state, &next, msg, sizeof(msg)) > 0);
  state = next;
  TEST_ASSERT_TRUE(state.mode_posted);
  // The alarm clears; its "false" goes out just as the network dies.
  in.alarms = 0;
  TEST_ASSERT_TRUE(tbBuildTelemetry(in, state, &next, msg, sizeof(msg)) > 0);
  state = next;
  TEST_ASSERT_EQUAL_UINT32(0, state.alarms_reported);
  // On the same connection it is not said twice; on a new one it is.
  TbTelemetryState unused;
  char same[2048];
  char again[2048];
  TEST_ASSERT_TRUE(tbBuildTelemetry(in, state, &unused, same, sizeof(same)) > 0);
  state = tbStateForNewConnection(state);
  TEST_ASSERT_FALSE(state.mode_posted);
  TEST_ASSERT_EQUAL_UINT32(1u << 3, state.alarms_reported);
  TEST_ASSERT_TRUE(tbBuildTelemetry(in, state, &next, again, sizeof(again)) > 0);
  TEST_ASSERT_TRUE(strlen(again) > strlen(same));
  TEST_ASSERT_TRUE(next.mode_posted);
  // An alarm never reported is never mentioned.
  TEST_ASSERT_EQUAL_UINT32(0, tbStateForNewConnection(TbTelemetryState{}).alarms_reported);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_writer_makes_a_flat_object);
  RUN_TEST(test_a_number_that_is_not_finite_is_left_out);
  RUN_TEST(test_an_object_without_members_is_empty_braces);
  RUN_TEST(test_text_is_escaped);
  RUN_TEST(test_a_member_that_does_not_fit_voids_the_object);
  RUN_TEST(test_standby_sends_the_measurements_and_the_standby_keys);
  RUN_TEST(test_a_measurement_without_value_is_not_sent);
  RUN_TEST(test_the_temperature_control_sends_its_keys_and_the_mode_once);
  RUN_TEST(test_the_mode_goes_out_when_temperature_joins_a_running_humidity_control);
  RUN_TEST(test_the_phototherapy_alone_is_not_a_control);
  RUN_TEST(test_every_alarm_has_its_key);
  RUN_TEST(test_an_alarm_is_true_while_active_and_false_once_when_it_clears);
  RUN_TEST(test_a_message_that_was_not_delivered_does_not_lose_the_false);
  RUN_TEST(test_a_message_that_does_not_fit_changes_nothing);
  RUN_TEST(test_the_longest_message_fits_in_the_buffer_of_the_client);
  RUN_TEST(test_the_configuration_says_who_the_unit_is);
  RUN_TEST(test_nothing_is_due_without_a_connection);
  RUN_TEST(test_a_connection_sends_the_configuration_and_then_every_five_seconds);
  RUN_TEST(test_the_period_survives_the_wrap_of_the_clock);
  RUN_TEST(test_over_the_2g_the_messages_say_so);
  RUN_TEST(test_the_wifi_wins_and_the_2g_waits_for_a_real_loss);
  RUN_TEST(test_the_period_over_the_2g_follows_what_the_unit_does);
  RUN_TEST(test_the_retries_over_the_2g_get_slower);
  RUN_TEST(test_a_new_connection_says_again_what_may_have_been_lost);
  return UNITY_END();
}
