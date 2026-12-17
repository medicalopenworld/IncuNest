// What the display shows of the alarms (stage D1 of the display,
// disp_alarm_view of incunest_dc_display_logic). The bitmasks are built as
// the board builds them: alarm_machine of incunest_dc_logic driven directly,
// then read with the functions send_state_to_hmi() uses.
#include <unity.h>

#include <cstdio>
#include <cstring>

#include "alarm_ids.h"
#include "alarm_policy.h"
#include "control_types.h"
#include "disp_alarm_view.h"
#include "hmi_alarms.h"
#include "modules/control/alarm_machine.h"

void setUp(void) { alarm_machine_init(); }
void tearDown(void) {}

namespace {

DispState baseState()
{
  DispState s    = {};
  s.alarmTest    = 255;
  s.linkBars     = -1;
  s.fields       = 24;
  return s;
}

// The alarm part of CTRL,STATE as the board fills it from its alarm machine.
DispState stateFromMachine()
{
  DispState s       = baseState();
  s.alarmBitmask    = alarm_machine_bitmask();
  s.silencedBitmask = alarm_machine_silenced_bitmask();
  uint32_t latched  = 0;
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    if (alarm_machine_is_latched(static_cast<AlarmId>(i))) {
      latched |= 1u << i;
    }
  }
  s.latchedBitmask = latched;
  s.audioSilenced  = hmiAudioSilencedField(s.alarmBitmask, alarm_machine_any_silenceable());
  return s;
}

// The table as the CTRL,ALM lines of the board fill it.
DispAlarmTable tableOfEveryAlarm()
{
  DispAlarmTable t;
  dispAlarmTableClear(&t);
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    char buf[ALARM_LINE_BUF_SIZE];
    const size_t n = hmiFormatAlarm(buf, sizeof(buf), static_cast<AlarmId>(i), true, ENGLISH);
    buf[n - 1]     = '\0';
    DispAlarm a    = {};
    TEST_ASSERT_TRUE(dispParseAlarm(buf, &a));
    dispAlarmTableStore(&t, a);
  }
  return t;
}

// Raises a condition past its announcement delay, so it is ACTIVE.
void raise(AlarmId id, uint32_t now_ms)
{
  alarm_machine_set_announce_delay(id, 0);
  alarm_machine_condition(id, true, now_ms);
  alarm_machine_tick(now_ms);
}

const DispAlarmRow *rowOf(const DispAlarmList &l, int id)
{
  for (int i = 0; i < l.count(); ++i) {
    if (l.row(i).id == id) {
      return &l.row(i);
    }
  }
  return nullptr;
}

} // namespace

void test_table(void)
{
  DispAlarmTable t;
  dispAlarmTableClear(&t);
  for (int i = 0; i < ALARM_COUNT; ++i) {
    TEST_ASSERT_FALSE(t.known[i]);
  }
  DispAlarm a = {};
  a.id        = ALARM_FAN_FAILURE;
  a.priority  = ALARM_PRIORITY_HIGH;
  snprintf(a.title, sizeof(a.title), "!!! FAN");
  dispAlarmTableStore(&t, a);
  TEST_ASSERT_TRUE(t.known[ALARM_FAN_FAILURE]);
  TEST_ASSERT_EQUAL_STRING("!!! FAN", t.by_id[ALARM_FAN_FAILURE].title);
  // Ids out of range are ignored, and touch nothing.
  a.id = 0;
  dispAlarmTableStore(&t, a);
  a.id = ALARM_COUNT;
  dispAlarmTableStore(&t, a);
  a.id = -3;
  dispAlarmTableStore(&t, a);
  TEST_ASSERT_FALSE(t.known[0]);
  dispAlarmTableClear(nullptr);
  dispAlarmTableStore(nullptr, a);
}

void test_empty_list(void)
{
  DispAlarmList l;
  DispAlarmTable t = tableOfEveryAlarm();
  l.update(baseState(), t, 0);
  TEST_ASSERT_EQUAL_INT(0, l.count());
  TEST_ASSERT_NULL(l.head());
  TEST_ASSERT_EQUAL_INT(-1, l.highest_priority());
}

void test_order_by_priority_then_age(void)
{
  const DispAlarmTable t = tableOfEveryAlarm();
  DispAlarmList l;
  DispState s = baseState();
  // LOW first, then MEDIUM, then two HIGH: the HIGH come first, the older
  // HIGH before the newer, whatever their ids.
  s.alarmBitmask = 1u << ALARM_HUMIDITY_DEVIATION;
  l.update(s, t, 1000);
  s.alarmBitmask |= 1u << ALARM_AIR_TEMP_DEVIATION_LOW;
  l.update(s, t, 2000);
  s.alarmBitmask |= 1u << ALARM_BATTERY_LOW;
  l.update(s, t, 3000);
  s.alarmBitmask |= 1u << ALARM_AIR_THERMAL_CUTOUT;
  l.update(s, t, 4000);
  TEST_ASSERT_EQUAL_INT(4, l.count());
  TEST_ASSERT_EQUAL_INT(ALARM_BATTERY_LOW, l.row(0).id);
  TEST_ASSERT_EQUAL_INT(ALARM_AIR_THERMAL_CUTOUT, l.row(1).id);
  TEST_ASSERT_EQUAL_INT(ALARM_AIR_TEMP_DEVIATION_LOW, l.row(2).id);
  TEST_ASSERT_EQUAL_INT(ALARM_HUMIDITY_DEVIATION, l.row(3).id);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, l.highest_priority());
  TEST_ASSERT_EQUAL_INT(ALARM_BATTERY_LOW, l.head()->id);
  TEST_ASSERT_TRUE(l.head()->text_known);
  // The order stays on later updates.
  l.update(s, t, 9000);
  TEST_ASSERT_EQUAL_INT(ALARM_BATTERY_LOW, l.row(0).id);
  TEST_ASSERT_EQUAL_INT(ALARM_AIR_THERMAL_CUTOUT, l.row(1).id);
  // The older one goes and comes back: now it is the newer.
  s.alarmBitmask &= ~(1u << ALARM_BATTERY_LOW);
  l.update(s, t, 10000);
  TEST_ASSERT_EQUAL_INT(ALARM_AIR_THERMAL_CUTOUT, l.row(0).id);
  s.alarmBitmask |= 1u << ALARM_BATTERY_LOW;
  l.update(s, t, 11000);
  TEST_ASSERT_EQUAL_INT(ALARM_AIR_THERMAL_CUTOUT, l.row(0).id);
  TEST_ASSERT_EQUAL_INT(ALARM_BATTERY_LOW, l.row(1).id);
  // Two appearing in the same update: lower id first.
  DispAlarmList m;
  s.alarmBitmask = (1u << ALARM_FAN_FAILURE) | (1u << ALARM_AIR_SENSOR_FAULT);
  m.update(s, t, 0);
  TEST_ASSERT_EQUAL_INT(ALARM_AIR_SENSOR_FAULT, m.row(0).id);
  TEST_ASSERT_EQUAL_INT(ALARM_FAN_FAILURE, m.row(1).id);
}

void test_alarm_without_text_takes_the_shared_priority(void)
{
  DispAlarmTable t;
  dispAlarmTableClear(&t);
  DispAlarmList l;
  DispState s    = baseState();
  s.alarmBitmask = 1u << ALARM_FAN_FAILURE;
  l.update(s, t, 0);
  TEST_ASSERT_EQUAL_INT(1, l.count());
  TEST_ASSERT_FALSE(l.row(0).text_known);
  TEST_ASSERT_EQUAL_INT(alarm_priority(ALARM_FAN_FAILURE), l.row(0).priority);
  s.alarmBitmask = 1u << ALARM_AIR_THERMAL_CUTOUT;
  l.update(s, t, 0);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, l.row(0).priority);
  // Bits outside the known ids (a newer board, or bit 0) are not listed.
  s.alarmBitmask = (1u << 0) | (1u << ALARM_COUNT) | (1u << 31);
  l.update(s, t, 0);
  TEST_ASSERT_EQUAL_INT(0, l.count());
}

void test_buttons_follow_the_board(void)
{
  const DispAlarmTable t = tableOfEveryAlarm();
  DispAlarmList l;

  // ACTIVE: Silence.
  raise(ALARM_FAN_FAILURE, 0);
  raise(ALARM_AIR_TEMP_DEVIATION_HIGH, 0);
  l.update(stateFromMachine(), t, 0);
  TEST_ASSERT_EQUAL(DispAlarmButton::Silence, rowOf(l, ALARM_FAN_FAILURE)->button);
  TEST_ASSERT_EQUAL(DispAlarmButton::Silence, rowOf(l, ALARM_AIR_TEMP_DEVIATION_HIGH)->button);

  // The operator silences one: Resume for it, the other still Silence (6.8.1).
  alarm_machine_silence(ALARM_FAN_FAILURE, ALARM_AUDIO_PAUSE_MS, 100);
  l.update(stateFromMachine(), t, 100);
  TEST_ASSERT_TRUE(rowOf(l, ALARM_FAN_FAILURE)->silenced);
  TEST_ASSERT_EQUAL(DispAlarmButton::Resume, rowOf(l, ALARM_FAN_FAILURE)->button);
  TEST_ASSERT_EQUAL(DispAlarmButton::Silence, rowOf(l, ALARM_AIR_TEMP_DEVIATION_HIGH)->button);

  // Both silenced: nothing left to silence (audioSilenced 1).
  alarm_machine_silence(ALARM_AIR_TEMP_DEVIATION_HIGH, ALARM_AUDIO_PAUSE_MS, 200);
  DispState s = stateFromMachine();
  TEST_ASSERT_EQUAL_INT(1, s.audioSilenced);
  l.update(s, t, 200);
  TEST_ASSERT_EQUAL(DispAlarmButton::Resume, rowOf(l, ALARM_FAN_FAILURE)->button);
  TEST_ASSERT_EQUAL(DispAlarmButton::Resume, rowOf(l, ALARM_AIR_TEMP_DEVIATION_HIGH)->button);

  // Resumed: Silence again.
  alarm_machine_unsilence(ALARM_FAN_FAILURE, 300);
  l.update(stateFromMachine(), t, 300);
  TEST_ASSERT_EQUAL(DispAlarmButton::Silence, rowOf(l, ALARM_FAN_FAILURE)->button);
}

void test_pending_alarm_offers_no_silence_when_nothing_is_active(void)
{
  const DispAlarmTable t = tableOfEveryAlarm();
  DispAlarmList l;
  // A condition inside its announcement delay is signalled (PENDING) but
  // cannot be silenced; with nothing ACTIVE the board says audioSilenced 1.
  alarm_machine_set_announce_delay(ALARM_HUMIDITY_DEVIATION, 60000);
  alarm_machine_condition(ALARM_HUMIDITY_DEVIATION, true, 0);
  alarm_machine_tick(0);
  const DispState s = stateFromMachine();
  TEST_ASSERT_EQUAL_INT(ALARM_STATE_PENDING, alarm_machine_state(ALARM_HUMIDITY_DEVIATION));
  TEST_ASSERT_TRUE((s.alarmBitmask >> ALARM_HUMIDITY_DEVIATION) & 1u);
  TEST_ASSERT_EQUAL_INT(1, s.audioSilenced);
  l.update(s, t, 0);
  TEST_ASSERT_EQUAL_INT(1, l.count());
  TEST_ASSERT_EQUAL(DispAlarmButton::None, l.row(0).button);
}

void test_latched_alarm_is_listed_with_reset(void)
{
  const DispAlarmTable t = tableOfEveryAlarm();
  DispAlarmList l;
  TEST_ASSERT_TRUE(alarm_is_latching(ALARM_HEATER_FAULT));
  raise(ALARM_HEATER_FAULT, 0);
  l.update(stateFromMachine(), t, 0);
  TEST_ASSERT_EQUAL(DispAlarmButton::Silence, rowOf(l, ALARM_HEATER_FAULT)->button);
  TEST_ASSERT_FALSE(rowOf(l, ALARM_HEATER_FAULT)->latched);

  // The cause goes: the board keeps it, latched, until a manual reset.
  alarm_machine_condition(ALARM_HEATER_FAULT, false, 5000);
  alarm_machine_tick(5000);
  DispState s = stateFromMachine();
  TEST_ASSERT_TRUE((s.latchedBitmask >> ALARM_HEATER_FAULT) & 1u);
  l.update(s, t, 5000);
  TEST_ASSERT_EQUAL_INT(1, l.count());
  TEST_ASSERT_TRUE(rowOf(l, ALARM_HEATER_FAULT)->latched);
  TEST_ASSERT_EQUAL(DispAlarmButton::Reset, rowOf(l, ALARM_HEATER_FAULT)->button);

  // Latched and silenced: Reset still, it is what ends it.
  alarm_machine_silence(ALARM_HEATER_FAULT, ALARM_AUDIO_PAUSE_MS, 6000);
  l.update(stateFromMachine(), t, 6000);
  TEST_ASSERT_EQUAL(DispAlarmButton::Reset, rowOf(l, ALARM_HEATER_FAULT)->button);

  // Listed even if a board sent it only in latchedBitmask.
  DispState only = baseState();
  only.latchedBitmask = 1u << ALARM_HEATER_FAULT;
  DispAlarmList m;
  m.update(only, t, 0);
  TEST_ASSERT_EQUAL_INT(1, m.count());
  TEST_ASSERT_EQUAL(DispAlarmButton::Reset, m.row(0).button);

  // Reset: gone.
  TEST_ASSERT_TRUE(alarm_machine_reset(ALARM_HEATER_FAULT, 7000));
  l.update(stateFromMachine(), t, 7000);
  TEST_ASSERT_EQUAL_INT(0, l.count());
}

void test_older_board_without_bitmask_uses_the_alm_lines(void)
{
  DispAlarmTable t = tableOfEveryAlarm(); // every one stored active
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    t.by_id[i].active = (i == ALARM_FAN_FAILURE || i == ALARM_NOISE_HIGH);
  }
  DispState s    = baseState();
  s.alarmBitmask = 0xFFFFFFFFu; // what the parser gives with fewer than 18 fields
  s.fields       = 17;
  DispAlarmList l;
  l.update(s, t, 0);
  TEST_ASSERT_EQUAL_INT(2, l.count());
  TEST_ASSERT_EQUAL_INT(ALARM_FAN_FAILURE, l.row(0).id);
  TEST_ASSERT_EQUAL_INT(ALARM_NOISE_HIGH, l.row(1).id);
  TEST_ASSERT_EQUAL(DispAlarmButton::Silence, l.row(0).button);
}

void test_flash_timing_of_table_2(void)
{
  // HIGH: 250 ms on, 250 ms off.
  for (uint32_t t = 0; t < 5000; ++t) {
    TEST_ASSERT_EQUAL((t % 500u) < 250u, dispAlarmFlashOn(ALARM_PRIORITY_HIGH, t));
  }
  TEST_ASSERT_TRUE(dispAlarmFlashOn(ALARM_PRIORITY_HIGH, 0));
  TEST_ASSERT_TRUE(dispAlarmFlashOn(ALARM_PRIORITY_HIGH, 249));
  TEST_ASSERT_FALSE(dispAlarmFlashOn(ALARM_PRIORITY_HIGH, 250));
  TEST_ASSERT_FALSE(dispAlarmFlashOn(ALARM_PRIORITY_HIGH, 499));
  TEST_ASSERT_TRUE(dispAlarmFlashOn(ALARM_PRIORITY_HIGH, 500));
  // MEDIUM: 750 ms on, 750 ms off.
  TEST_ASSERT_TRUE(dispAlarmFlashOn(ALARM_PRIORITY_MEDIUM, 0));
  TEST_ASSERT_TRUE(dispAlarmFlashOn(ALARM_PRIORITY_MEDIUM, 749));
  TEST_ASSERT_FALSE(dispAlarmFlashOn(ALARM_PRIORITY_MEDIUM, 750));
  TEST_ASSERT_FALSE(dispAlarmFlashOn(ALARM_PRIORITY_MEDIUM, 1499));
  TEST_ASSERT_TRUE(dispAlarmFlashOn(ALARM_PRIORITY_MEDIUM, 1500));
  // Frequencies and duty cycle inside Table 2.
  int on_high = 0, on_med = 0;
  for (uint32_t t = 0; t < 60000; ++t) {
    on_high += dispAlarmFlashOn(ALARM_PRIORITY_HIGH, t);
    on_med += dispAlarmFlashOn(ALARM_PRIORITY_MEDIUM, t);
  }
  TEST_ASSERT_EQUAL_INT(30000, on_high); // 50 %
  TEST_ASSERT_EQUAL_INT(30000, on_med);
  // LOW: steady.
  for (uint32_t t = 0; t < 5000; t += 7) {
    TEST_ASSERT_TRUE(dispAlarmFlashOn(ALARM_PRIORITY_LOW, t));
  }
  // No alarm: off. An unknown priority flashes as HIGH.
  TEST_ASSERT_FALSE(dispAlarmFlashOn(-1, 0));
  TEST_ASSERT_EQUAL(dispAlarmFlashOn(ALARM_PRIORITY_HIGH, 300), dispAlarmFlashOn(7, 300));
  TEST_ASSERT_EQUAL(dispAlarmFlashOn(ALARM_PRIORITY_HIGH, 100), dispAlarmFlashOn(7, 100));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_table);
  RUN_TEST(test_empty_list);
  RUN_TEST(test_order_by_priority_then_age);
  RUN_TEST(test_alarm_without_text_takes_the_shared_priority);
  RUN_TEST(test_buttons_follow_the_board);
  RUN_TEST(test_pending_alarm_offers_no_silence_when_nothing_is_active);
  RUN_TEST(test_latched_alarm_is_listed_with_reset);
  RUN_TEST(test_older_board_without_bitmask_uses_the_alm_lines);
  RUN_TEST(test_flash_timing_of_table_2);
  return UNITY_END();
}
