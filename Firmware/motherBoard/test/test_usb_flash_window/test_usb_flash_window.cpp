// Ventana de grabacion por USB sin BOOT. Ver modules/comm/usb_flash_window.h.

#include <unity.h>

#include "modules/comm/usb_flash_window.h"

static UsbFlashWindow w;

void setUp(void) { usb_flash_window_init(&w, 300, 0); }
void tearDown(void) {}

// Un host que manda tramas en [from, to): devuelve el primer instante en que
// la ventana deja de esperar, o `to` si sigue esperando.
static uint32_t run(uint32_t from, uint32_t to, bool sof) {
  for (uint32_t t = from; t < to; t += 5) {
    const uint16_t frame = sof ? (uint16_t)(t & 0x7FF) : w.lastFrame;
    if (!usb_flash_window_wait(&w, t, frame)) return t;
  }
  return to;
}

void test_no_pc_boots_at_the_detect_deadline(void) {
  TEST_ASSERT_EQUAL_UINT32(USB_FLASH_DETECT_UNTIL_MS, run(300, 60000, false));
  TEST_ASSERT_FALSE(w.host);
}

void test_slow_boot_without_pc_adds_no_wait(void) {
  usb_flash_window_init(&w, 1500, 0);
  TEST_ASSERT_FALSE(usb_flash_window_wait(&w, 1500, 0));
}

void test_pc_holds_the_port_and_then_boots(void) {
  const uint32_t end = run(305, 60000, true);
  TEST_ASSERT_TRUE(w.host);
  TEST_ASSERT_EQUAL_UINT32(w.hostSinceMs + USB_FLASH_HOLD_MS, end);
}

void test_pc_seen_late_but_before_the_deadline(void) {
  TEST_ASSERT_EQUAL_UINT32(900, run(300, 900, false));
  TEST_ASSERT_EQUAL_UINT32(5000, run(900, 5000, true));
}

void test_isolated_changes_are_not_a_pc(void) {
  usb_flash_window_wait(&w, 400, 7);
  usb_flash_window_wait(&w, 405, 9);
  TEST_ASSERT_FALSE(w.host);
  TEST_ASSERT_FALSE(usb_flash_window_wait(&w, USB_FLASH_DETECT_UNTIL_MS, 9));
}

void test_unplugging_resumes_the_boot(void) {
  run(305, 5000, true);
  const uint32_t end = run(5000, 60000, false);
  TEST_ASSERT_EQUAL_UINT32(w.lastChangeMs + USB_FLASH_HOST_LOST_MS, end);
}

void test_short_gap_during_enumeration_keeps_waiting(void) {
  run(305, 1000, true);
  TEST_ASSERT_EQUAL_UINT32(2500, run(1000, 2500, false));
  TEST_ASSERT_EQUAL_UINT32(6000, run(2500, 6000, true));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_no_pc_boots_at_the_detect_deadline);
  RUN_TEST(test_slow_boot_without_pc_adds_no_wait);
  RUN_TEST(test_pc_holds_the_port_and_then_boots);
  RUN_TEST(test_pc_seen_late_but_before_the_deadline);
  RUN_TEST(test_isolated_changes_are_not_a_pc);
  RUN_TEST(test_unplugging_resumes_the_boot);
  RUN_TEST(test_short_gap_during_enumeration_keeps_waiting);
  return UNITY_END();
}
