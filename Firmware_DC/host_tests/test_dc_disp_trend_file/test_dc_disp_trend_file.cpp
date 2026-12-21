// File format of the 24 h trend of the display (stage D7b, disp_trend_file of
// incunest_dc_display_logic): the cases of test_trend_file of the current
// display. The format is byte-identical to it (/trend.bin, magic "ITRN" v1).
#include <unity.h>

#include <cstring>
#include <vector>

#include "disp_trend_file.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

constexpr int64_t BASE = 170000000;  // ~ epoch/10 slots of 2026

struct Ring {
  std::vector<int16_t> block;
  TrendStore st;
  TrendEvents ev;
  explicit Ring(int cap) : block(trend_store_bytes(cap) / 2, 0x7777) {
    trend_store_init(&st, block.data(), cap);
    trend_events_init(&ev);
  }
};

// Value recognisable by slot and series. `tag` tells "file" from "live".
int16_t val(int64_t slot, int ser, int tag = 0) {
  return (int16_t)(1000 * ser + (slot % 500) + tag);
}

TrendSample sampleAt(int64_t slot, int tag = 0) {
  TrendSample s;
  for (int i = 0; i < TREND_SERIES; i++) s.v[i] = val(slot, i, tag);
  return s;
}

void fill(Ring &r, int64_t from, int64_t to, int tag = 0) {
  for (int64_t s = from; s <= to; s++) {
    const TrendSample x = sampleAt(s, tag);
    TEST_ASSERT_TRUE(trend_store_record(&r.st, s, &x));
  }
}

std::vector<uint8_t> serializeOf(const Ring &r) {
  std::vector<uint8_t> buf(trend_file_max_bytes(r.st.capacity));
  const size_t n = trend_file_serialize(&r.st, &r.ev, buf.data(), buf.size());
  TEST_ASSERT_TRUE(n > 0);
  buf.resize(n);
  return buf;
}

uint32_t rd32(const std::vector<uint8_t> &b, size_t o) {
  return (uint32_t)b[o] | ((uint32_t)b[o + 1] << 8) | ((uint32_t)b[o + 2] << 16) |
         ((uint32_t)b[o + 3] << 24);
}
uint16_t rd16(const std::vector<uint8_t> &b, size_t o) {
  return (uint16_t)(b[o] | (b[o + 1] << 8));
}
void wr32(std::vector<uint8_t> &b, size_t o, uint32_t v) {
  for (int i = 0; i < 4; i++) b[o + i] = (uint8_t)(v >> (8 * i));
}
void wr16(std::vector<uint8_t> &b, size_t o, uint16_t v) {
  b[o] = (uint8_t)v;
  b[o + 1] = (uint8_t)(v >> 8);
}
// Recomputes the header CRC after touching a field, to prove that the
// rejection comes from the FIELD and not from the CRC.
void fixHeaderCrc(std::vector<uint8_t> &b) {
  wr32(b, 28, trend_crc32(b.data(), 28));
}

// Ring of 16 slots with 6 samples (one with no data in the middle) and two
// events.
Ring sampleRing() {
  Ring r(16);
  fill(r, BASE, BASE + 2);
  TrendSample gap = trend_empty_sample();
  trend_store_record(&r.st, BASE + 4, &gap);  // BASE+3 stays without data
  fill(r, BASE + 5, BASE + 5);
  trend_events_add(&r.ev, BASE + 1, 5, 2, true);
  trend_events_add(&r.ev, BASE + 4, 5, 2, false);
  return r;
}

void assertSameSlots(const TrendStore &a, const TrendStore &b, int64_t from,
                     int64_t to) {
  for (int64_t s = from; s <= to; s++)
    for (int ser = 0; ser < TREND_SERIES; ser++)
      TEST_ASSERT_EQUAL_INT16(trend_store_value(&a, ser, s),
                              trend_store_value(&b, ser, s));
}

}  // namespace

void test_crc32_matches_the_ieee_check_value(void) {
  const uint8_t v[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, trend_crc32(v, sizeof(v)));
  TEST_ASSERT_EQUAL_HEX32(0u, trend_crc32(v, 0));
}

void test_max_bytes_for_24h_is_104224(void) {
  TEST_ASSERT_EQUAL_UINT32(32u + 6u * 8640u * 2u + 64u * 8u,
                           (uint32_t)trend_file_max_bytes(8640));
  TEST_ASSERT_EQUAL_UINT32(104224u, (uint32_t)trend_file_max_bytes(8640));
}

void test_header_layout_is_the_documented_one(void) {
  Ring r(16);
  fill(r, BASE, BASE + 4);
  const std::vector<uint8_t> b = serializeOf(r);
  TEST_ASSERT_EQUAL_UINT32(32u + 6u * 5u * 2u, (uint32_t)b.size());
  TEST_ASSERT_EQUAL_UINT8('I', b[0]);
  TEST_ASSERT_EQUAL_UINT8('T', b[1]);
  TEST_ASSERT_EQUAL_UINT8('R', b[2]);
  TEST_ASSERT_EQUAL_UINT8('N', b[3]);
  TEST_ASSERT_EQUAL_UINT16(1, rd16(b, 4));
  TEST_ASSERT_EQUAL_UINT16(32, rd16(b, 6));
  TEST_ASSERT_EQUAL_UINT32(10, rd32(b, 8));
  TEST_ASSERT_EQUAL_UINT32(5, rd32(b, 12));
  TEST_ASSERT_EQUAL_UINT32((uint32_t)((BASE + 4) * 10), rd32(b, 16));
  TEST_ASSERT_EQUAL_UINT16(6, rd16(b, 20));
  TEST_ASSERT_EQUAL_UINT16(0, rd16(b, 22));
  TEST_ASSERT_EQUAL_HEX32(trend_crc32(b.data() + 32, b.size() - 32), rd32(b, 24));
  TEST_ASSERT_EQUAL_HEX32(trend_crc32(b.data(), 28), rd32(b, 28));
}

void test_series_are_planar_oldest_first_little_endian(void) {
  Ring r(16);
  fill(r, BASE, BASE + 2);  // 3 slots
  const std::vector<uint8_t> b = serializeOf(r);
  // Series 0 (air): 3 values; series 1 starts after them.
  for (int i = 0; i < 3; i++)
    TEST_ASSERT_EQUAL_INT16(val(BASE + i, 0), (int16_t)rd16(b, 32 + 2 * i));
  for (int i = 0; i < 3; i++)
    TEST_ASSERT_EQUAL_INT16(val(BASE + i, 1), (int16_t)rd16(b, 32 + 2 * 3 + 2 * i));
}

void test_serialize_refuses_nothing_to_save_or_no_room(void) {
  Ring empty(16);
  std::vector<uint8_t> buf(1024);
  TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)trend_file_serialize(&empty.st, &empty.ev,
                                                              buf.data(), buf.size()));
  Ring r(16);
  fill(r, BASE, BASE + 4);
  TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)trend_file_serialize(&r.st, &r.ev,
                                                              buf.data(), 40));
  TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)trend_file_serialize(&r.st, &r.ev, nullptr, 1024));
}

// Without time the model uses small monotonic slots: they would be epochs of
// 1970 and would be restored in the wrong place. The dump requires a real
// epoch.
void test_serialize_refuses_slots_that_are_not_epochs(void) {
  Ring r(16);
  fill(r, 5, 9);
  r.st.lastSlot = -3;
  std::vector<uint8_t> buf(1024);
  TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)trend_file_serialize(&r.st, &r.ev,
                                                              buf.data(), buf.size()));
  Ring far(16);
  fill(far, 5, 9);
  far.st.lastSlot = (int64_t)5000000000LL;  // > u32 in seconds
  TEST_ASSERT_EQUAL_UINT32(0, (uint32_t)trend_file_serialize(&far.st, &far.ev,
                                                              buf.data(), buf.size()));
}

void test_only_events_inside_the_stored_range_are_saved(void) {
  Ring r(16);
  fill(r, BASE, BASE + 4);
  trend_events_add(&r.ev, BASE - 50, 1, 1, true);   // earlier than the ring
  trend_events_add(&r.ev, BASE + 2, 2, 0, true);
  const std::vector<uint8_t> b = serializeOf(r);
  TEST_ASSERT_EQUAL_UINT16(1, rd16(b, 22));
}

void test_roundtrip_restores_every_slot_and_event(void) {
  Ring src = sampleRing();
  const std::vector<uint8_t> b = serializeOf(src);

  Ring dst(16);
  int restored = -1;
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), BASE + 8, &dst.st,
                                           &dst.ev, &restored));
  TEST_ASSERT_EQUAL_INT(6, restored);
  TEST_ASSERT_EQUAL_INT64(BASE + 5, dst.st.lastSlot);
  TEST_ASSERT_EQUAL_INT(6, dst.st.count);
  assertSameSlots(src.st, dst.st, BASE, BASE + 5);
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_store_value(&dst.st, TREND_AIR, BASE + 3));

  TEST_ASSERT_EQUAL_INT(2, dst.ev.count);
  TrendEvent e0, e1;
  TEST_ASSERT_TRUE(trend_events_get(&dst.ev, 0, &e0));
  TEST_ASSERT_TRUE(trend_events_get(&dst.ev, 1, &e1));
  TEST_ASSERT_EQUAL_INT64(BASE + 1, e0.slot);
  TEST_ASSERT_EQUAL_UINT8(5, e0.id);
  TEST_ASSERT_EQUAL_UINT8(2, e0.priority);
  TEST_ASSERT_TRUE(e0.raised);
  TEST_ASSERT_EQUAL_INT64(BASE + 4, e1.slot);
  TEST_ASSERT_FALSE(e1.raised);
}

void test_validate_reports_the_header_fields(void) {
  Ring src = sampleRing();
  const std::vector<uint8_t> b = serializeOf(src);
  TrendFileInfo info = {};
  TEST_ASSERT_EQUAL_INT(TREND_FILE_OK, trend_file_validate(b.data(), b.size(), &info));
  TEST_ASSERT_EQUAL_INT(6, info.count);
  TEST_ASSERT_EQUAL_INT64(BASE + 5, info.lastSlot);
  TEST_ASSERT_EQUAL_INT(2, info.eventCount);
}

void test_validate_rejects_bad_lengths(void) {
  Ring src = sampleRing();
  std::vector<uint8_t> b = serializeOf(src);
  TEST_ASSERT_EQUAL_INT(TREND_FILE_BAD_LENGTH, trend_file_validate(b.data(), 0, nullptr));
  TEST_ASSERT_EQUAL_INT(TREND_FILE_BAD_LENGTH, trend_file_validate(b.data(), 31, nullptr));
  TEST_ASSERT_EQUAL_INT(TREND_FILE_BAD_LENGTH,
                        trend_file_validate(b.data(), b.size() - 1, nullptr));
  b.push_back(0);
  TEST_ASSERT_EQUAL_INT(TREND_FILE_BAD_LENGTH,
                        trend_file_validate(b.data(), b.size(), nullptr));
}

void test_validate_rejects_bad_magic(void) {
  Ring src = sampleRing();
  std::vector<uint8_t> b = serializeOf(src);
  b[0] ^= 0xFF;
  TEST_ASSERT_EQUAL_INT(TREND_FILE_BAD_MAGIC, trend_file_validate(b.data(), b.size(), nullptr));
}

void test_validate_rejects_other_versions_even_with_a_valid_header_crc(void) {
  Ring src = sampleRing();
  std::vector<uint8_t> b = serializeOf(src);
  wr16(b, 4, 2);
  fixHeaderCrc(b);
  TEST_ASSERT_EQUAL_INT(TREND_FILE_BAD_VERSION, trend_file_validate(b.data(), b.size(), nullptr));
}

void test_validate_rejects_absurd_header_fields(void) {
  Ring src = sampleRing();
  const std::vector<uint8_t> good = serializeOf(src);
  struct Case {
    size_t off;
    int bytes;
    uint32_t value;
  };
  const Case cases[] = {
      {6, 2, 40},    // headerSize
      {8, 4, 5},     // slotSeconds
      {20, 2, 5},    // series
      {12, 4, 0},    // count 0
  };
  for (const Case &c : cases) {
    std::vector<uint8_t> b = good;
    if (c.bytes == 2) wr16(b, c.off, (uint16_t)c.value);
    else wr32(b, c.off, c.value);
    fixHeaderCrc(b);
    TEST_ASSERT_EQUAL_INT(TREND_FILE_BAD_HEADER,
                          trend_file_validate(b.data(), b.size(), nullptr));
  }
}

void test_validate_rejects_any_flipped_bit_in_header_or_payload(void) {
  Ring src = sampleRing();
  const std::vector<uint8_t> good = serializeOf(src);
  // Any altered byte (without fixing the CRCs) has to be rejected.
  for (size_t i = 0; i < good.size(); i++) {
    std::vector<uint8_t> b = good;
    b[i] ^= 0x01;
    TEST_ASSERT_NOT_EQUAL_MESSAGE(TREND_FILE_OK,
                                  trend_file_validate(b.data(), b.size(), nullptr),
                                  "an altered byte passed the validation");
  }
}

void test_restore_of_a_corrupt_file_changes_nothing(void) {
  Ring src = sampleRing();
  std::vector<uint8_t> b = serializeOf(src);
  b[40] ^= 0x10;  // payload
  Ring dst(16);
  fill(dst, BASE + 100, BASE + 102, 77);
  trend_events_add(&dst.ev, BASE + 101, 9, 1, true);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_INVALID,
                        trend_file_restore(b.data(), b.size(), BASE + 110, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(3, dst.st.count);
  TEST_ASSERT_EQUAL_INT64(BASE + 102, dst.st.lastSlot);
  TEST_ASSERT_EQUAL_INT(1, dst.ev.count);
}

void test_a_file_from_the_future_is_rejected_with_a_one_slot_tolerance(void) {
  Ring src = sampleRing();  // last slot BASE+5
  const std::vector<uint8_t> b = serializeOf(src);
  Ring dst(16);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_FUTURE,
                        trend_file_restore(b.data(), b.size(), BASE + 3, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(0, dst.st.count);
  TEST_ASSERT_EQUAL_INT(0, dst.ev.count);
  // now+1 == last: inside the rounding tolerance.
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), BASE + 4, &dst.st,
                                           &dst.ev, nullptr));
}

void test_the_power_off_gap_is_filled_with_no_data(void) {
  Ring src(64);
  fill(src, 1000 + BASE, 1019 + BASE);
  const std::vector<uint8_t> b = serializeOf(src);

  // 30 min off = 180 slots... here 30 slots to fit in the ring.
  Ring dst(64);
  fill(dst, 1050 + BASE, 1050 + BASE, 500);  // first live sample
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), 1050 + BASE, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(20 + 30 + 1, dst.st.count);
  TEST_ASSERT_EQUAL_INT64(1050 + BASE, dst.st.lastSlot);
  for (int64_t s = 1020; s <= 1049; s++)
    for (int ser = 0; ser < TREND_SERIES; ser++)
      TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_store_value(&dst.st, ser, s + BASE));
  assertSameSlots(src.st, dst.st, 1000 + BASE, 1019 + BASE);
  TEST_ASSERT_EQUAL_INT16(val(1050 + BASE, TREND_AIR, 500),
                          trend_store_value(&dst.st, TREND_AIR, 1050 + BASE));
}

void test_live_samples_win_where_they_overlap_the_file(void) {
  Ring src(64);
  fill(src, 1000 + BASE, 1019 + BASE);
  const std::vector<uint8_t> b = serializeOf(src);

  Ring dst(64);
  fill(dst, 1015 + BASE, 1030 + BASE, 900);  // the current session already covers 1015..1030
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), 1030 + BASE, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(31, dst.st.count);  // 1000..1030
  for (int64_t s = 1000; s <= 1014; s++)
    TEST_ASSERT_EQUAL_INT16(val(s + BASE, TREND_AIR, 0),
                            trend_store_value(&dst.st, TREND_AIR, s + BASE));
  for (int64_t s = 1015; s <= 1030; s++)
    TEST_ASSERT_EQUAL_INT16(val(s + BASE, TREND_AIR, 900),
                            trend_store_value(&dst.st, TREND_AIR, s + BASE));
}

void test_what_does_not_fit_is_dropped_from_the_old_side(void) {
  Ring src(32);
  fill(src, BASE, BASE + 19);  // 20 slots
  const std::vector<uint8_t> b = serializeOf(src);

  Ring dst(8);
  int restored = 0;
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), BASE + 19, &dst.st,
                                           &dst.ev, &restored));
  TEST_ASSERT_EQUAL_INT(8, restored);
  TEST_ASSERT_EQUAL_INT(8, dst.st.count);
  TEST_ASSERT_EQUAL_INT64(BASE + 12, trend_store_first_slot(&dst.st));
  assertSameSlots(src.st, dst.st, BASE + 12, BASE + 19);
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_store_value(&dst.st, TREND_AIR, BASE + 11));
}

void test_a_file_that_no_longer_falls_in_the_ring_is_stale(void) {
  Ring src(64);
  fill(src, BASE, BASE + 9);
  const std::vector<uint8_t> b = serializeOf(src);

  // now - last = 63 < capacity: it still falls in the ring.
  Ring ok(64);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), BASE + 9 + 63, &ok.st,
                                           &ok.ev, nullptr));
  // now - last = 64: not any more.
  Ring stale(64);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_STALE,
                        trend_file_restore(b.data(), b.size(), BASE + 9 + 64, &stale.st,
                                           &stale.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(0, stale.st.count);
}

void test_a_gap_too_big_for_the_free_room_is_stale_too(void) {
  Ring src(64);
  fill(src, BASE, BASE + 9);
  const std::vector<uint8_t> b = serializeOf(src);
  Ring dst(64);
  fill(dst, BASE + 5000, BASE + 5002);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_STALE,
                        trend_file_restore(b.data(), b.size(), BASE + 5002, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(3, dst.st.count);
}

void test_file_events_go_before_the_live_ones_without_duplicating(void) {
  Ring src(64);
  fill(src, BASE, BASE + 19);
  trend_events_add(&src.ev, BASE + 3, 5, 2, true);
  trend_events_add(&src.ev, BASE + 18, 6, 1, true);  // will overlap a live one
  const std::vector<uint8_t> b = serializeOf(src);

  Ring dst(64);
  fill(dst, BASE + 15, BASE + 25, 900);
  trend_events_add(&dst.ev, BASE + 16, 6, 1, true);  // the same edge, already live
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), BASE + 25, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(2, dst.ev.count);
  TrendEvent a, c;
  TEST_ASSERT_TRUE(trend_events_get(&dst.ev, 0, &a));
  TEST_ASSERT_TRUE(trend_events_get(&dst.ev, 1, &c));
  TEST_ASSERT_EQUAL_INT64(BASE + 3, a.slot);
  TEST_ASSERT_EQUAL_INT64(BASE + 16, c.slot);
}

void test_events_older_than_the_restored_range_are_dropped(void) {
  Ring src(32);
  fill(src, BASE, BASE + 19);
  trend_events_add(&src.ev, BASE + 2, 1, 0, true);    // outside the 8 that fit
  trend_events_add(&src.ev, BASE + 15, 2, 2, true);   // inside
  const std::vector<uint8_t> b = serializeOf(src);
  Ring dst(8);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), BASE + 19, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(1, dst.ev.count);
  TrendEvent e;
  TEST_ASSERT_TRUE(trend_events_get(&dst.ev, 0, &e));
  TEST_ASSERT_EQUAL_INT64(BASE + 15, e.slot);
}

void test_prepending_events_respects_the_ring_capacity(void) {
  Ring src(32);
  fill(src, BASE, BASE + 19);
  for (int i = 0; i < 10; i++)
    trend_events_add(&src.ev, BASE + i, (uint8_t)(10 + i), 1, true);
  const std::vector<uint8_t> b = serializeOf(src);

  Ring dst(64);
  fill(dst, BASE + 40, BASE + 45, 900);
  for (int i = 0; i < 60; i++)
    trend_events_add(&dst.ev, BASE + 40 + (i % 5), (uint8_t)(50 + i), 1, true);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), BASE + 45, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(TREND_MAX_EVENTS, dst.ev.count);
  // The 60 live ones are kept; of the ones of the file the 4 most recent go in.
  TrendEvent first, last;
  TEST_ASSERT_TRUE(trend_events_get(&dst.ev, 0, &first));
  TEST_ASSERT_TRUE(trend_events_get(&dst.ev, TREND_MAX_EVENTS - 1, &last));
  TEST_ASSERT_EQUAL_INT64(BASE + 6, first.slot);
  TEST_ASSERT_EQUAL_UINT8((uint8_t)(50 + 59), last.id);
}

void test_a_full_24h_ring_roundtrips_within_the_max_size(void) {
  Ring src(TREND_CAPACITY);
  // A whole day with a 2 h gap.
  fill(src, BASE, BASE + 3000);
  TrendSample gap = trend_empty_sample();
  trend_store_record(&src.st, BASE + 3000 + 721, &gap);
  fill(src, BASE + 3000 + 722, BASE + 8639);
  const std::vector<uint8_t> b = serializeOf(src);
  TEST_ASSERT_TRUE(b.size() <= trend_file_max_bytes(TREND_CAPACITY));

  Ring dst(TREND_CAPACITY);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), BASE + 8639, &dst.st,
                                           &dst.ev, nullptr));
  TEST_ASSERT_EQUAL_INT(src.st.count, dst.st.count);
  assertSameSlots(src.st, dst.st, trend_store_first_slot(&src.st), BASE + 8639);
}

// ---------------------------------------------------------------------------
// Jobs spread over passes

void test_incremental_crc_equals_the_one_shot_crc_for_any_split(void) {
  std::vector<uint8_t> data(1000);
  for (size_t i = 0; i < data.size(); i++) data[i] = (uint8_t)(i * 31u + 7u);
  const uint32_t whole = trend_crc32(data.data(), data.size());
  const size_t cuts[] = {1, 3, 7, 64, 333, 999};
  for (size_t cut : cuts) {
    uint32_t st = TREND_CRC_INIT;
    st = trend_crc32_update(st, data.data(), cut);
    st = trend_crc32_update(st, data.data() + cut, data.size() - cut);
    TEST_ASSERT_EQUAL_HEX32(whole, trend_crc32_final(st));
  }
  TEST_ASSERT_EQUAL_HEX32(0u, trend_crc32_final(TREND_CRC_INIT));
}

namespace {
// Serializes in slices to the end; returns the passes.
int serializeSliced(TrendSerializer *z, TrendJobStatus *outStatus) {
  int steps = 0;
  for (;;) {
    steps++;
    const TrendJobStatus st = trend_ser_step(z);
    if (st != TREND_JOB_MORE) {
      *outStatus = st;
      return steps;
    }
    if (steps > 100000) {
      *outStatus = TREND_JOB_FAIL;
      return steps;
    }
  }
}
}  // namespace

void test_sliced_serialization_is_byte_identical_to_the_one_shot(void) {
  Ring src = sampleRing();
  const std::vector<uint8_t> oneShot = serializeOf(src);

  std::vector<uint8_t> out(trend_file_max_bytes(16));
  TrendSerializer z;
  TEST_ASSERT_TRUE(trend_ser_begin(&z, &src.st, &src.ev, out.data(), out.size()));
  TrendJobStatus st;
  serializeSliced(&z, &st);
  TEST_ASSERT_EQUAL_INT(TREND_JOB_DONE, st);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)oneShot.size(), (uint32_t)trend_ser_size(&z));
  TEST_ASSERT_EQUAL_INT(0, memcmp(oneShot.data(), out.data(), oneShot.size()));
}

// A whole day does not fit in one pass: the slice is bounded.
void test_a_24h_serialization_takes_many_bounded_steps(void) {
  Ring src(TREND_CAPACITY);
  fill(src, BASE, BASE + 8639);
  std::vector<uint8_t> out(trend_file_max_bytes(TREND_CAPACITY));
  TrendSerializer z;
  TEST_ASSERT_TRUE(trend_ser_begin(&z, &src.st, &src.ev, out.data(), out.size()));
  TrendJobStatus st;
  const int steps = serializeSliced(&z, &st);
  TEST_ASSERT_EQUAL_INT(TREND_JOB_DONE, st);
  // 51 840 values / 4096 per slice = 13 slices, plus ~7 of CRC.
  TEST_ASSERT_TRUE(steps >= 13 + 6);
  // And the result is the same valid file.
  TrendFileInfo info;
  TEST_ASSERT_EQUAL_INT(TREND_FILE_OK, trend_file_validate(out.data(), trend_ser_size(&z), &info));
  TEST_ASSERT_EQUAL_INT(8640, info.count);
}

void test_a_sample_between_serialization_steps_forces_a_restart(void) {
  Ring src(TREND_CAPACITY);
  fill(src, BASE, BASE + 8639);
  std::vector<uint8_t> out(trend_file_max_bytes(TREND_CAPACITY));
  TrendSerializer z;
  TEST_ASSERT_TRUE(trend_ser_begin(&z, &src.st, &src.ev, out.data(), out.size()));
  TEST_ASSERT_EQUAL_INT(TREND_JOB_MORE, trend_ser_step(&z));
  const TrendSample x = sampleAt(BASE + 8640);
  TEST_ASSERT_TRUE(trend_store_record(&src.st, BASE + 8640, &x));  // the ring turns
  TEST_ASSERT_EQUAL_INT(TREND_JOB_RESTART, trend_ser_step(&z));
  // Restarted, it finishes and reflects the new ring.
  TEST_ASSERT_TRUE(trend_ser_begin(&z, &src.st, &src.ev, out.data(), out.size()));
  TrendJobStatus st;
  serializeSliced(&z, &st);
  TEST_ASSERT_EQUAL_INT(TREND_JOB_DONE, st);
  TrendFileInfo info;
  TEST_ASSERT_EQUAL_INT(TREND_FILE_OK, trend_file_validate(out.data(), trend_ser_size(&z), &info));
  TEST_ASSERT_EQUAL_INT64(BASE + 8640, info.lastSlot);
}

void test_ser_begin_refuses_what_the_one_shot_refuses(void) {
  Ring empty(16);
  std::vector<uint8_t> buf(1024);
  TrendSerializer z;
  TEST_ASSERT_FALSE(trend_ser_begin(&z, &empty.st, &empty.ev, buf.data(), buf.size()));
  Ring r(16);
  fill(r, BASE, BASE + 4);
  TEST_ASSERT_FALSE(trend_ser_begin(&z, &r.st, &r.ev, buf.data(), 40));
  TEST_ASSERT_FALSE(trend_ser_begin(&z, &r.st, &r.ev, nullptr, 1024));
}

namespace {
// Restores in slices; returns the passes.
int restoreSliced(TrendRestoreJob *r) {
  int steps = 0;
  while (trend_restore_step(r) == TREND_JOB_MORE && ++steps < 100000) {
  }
  return steps + 1;
}
}  // namespace

void test_sliced_restore_equals_the_one_shot_restore(void) {
  Ring src(64);
  fill(src, 1000 + BASE, 1019 + BASE);
  trend_events_add(&src.ev, 1003 + BASE, 5, 2, true);
  const std::vector<uint8_t> b = serializeOf(src);

  Ring one(64), sliced(64);
  fill(one, 1050 + BASE, 1050 + BASE, 500);
  fill(sliced, 1050 + BASE, 1050 + BASE, 500);
  int restoredOne = 0;
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK,
                        trend_file_restore(b.data(), b.size(), 1050 + BASE, &one.st,
                                           &one.ev, &restoredOne));
  TrendRestoreJob job;
  trend_restore_begin(&job, b.data(), b.size(), 1050 + BASE, &sliced.st, &sliced.ev);
  restoreSliced(&job);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK, job.result);
  TEST_ASSERT_EQUAL_INT(restoredOne, job.restored);
  TEST_ASSERT_EQUAL_INT(one.st.count, sliced.st.count);
  assertSameSlots(one.st, sliced.st, 1000 + BASE, 1050 + BASE);
  TEST_ASSERT_EQUAL_INT(one.ev.count, sliced.ev.count);
}

void test_a_24h_restore_takes_many_bounded_steps(void) {
  Ring src(TREND_CAPACITY);
  fill(src, BASE, BASE + 8639);
  const std::vector<uint8_t> b = serializeOf(src);
  Ring dst(TREND_CAPACITY);
  TrendRestoreJob job;
  trend_restore_begin(&job, b.data(), b.size(), BASE + 8639, &dst.st, &dst.ev);
  const int steps = restoreSliced(&job);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK, job.result);
  TEST_ASSERT_EQUAL_INT(8640, dst.st.count);
  // CRC of ~104 KB in slices of 16 KB (7) + 8640 slots in slices of 4096 (3).
  TEST_ASSERT_TRUE(steps >= 7 + 3);
  assertSameSlots(src.st, dst.st, BASE, BASE + 8639);
}

void test_sliced_restore_reports_each_rejection(void) {
  Ring src = sampleRing();
  const std::vector<uint8_t> good = serializeOf(src);

  std::vector<uint8_t> bad = good;
  bad[40] ^= 0x10;  // payload: only the CRC in slices sees it
  Ring a(16);
  TrendRestoreJob j;
  trend_restore_begin(&j, bad.data(), bad.size(), BASE + 8, &a.st, &a.ev);
  restoreSliced(&j);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_INVALID, j.result);
  TEST_ASSERT_EQUAL_INT(0, a.st.count);

  trend_restore_begin(&j, good.data(), good.size(), BASE + 3, &a.st, &a.ev);
  restoreSliced(&j);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_FUTURE, j.result);

  trend_restore_begin(&j, good.data(), good.size(), BASE + 5 + 16, &a.st, &a.ev);
  restoreSliced(&j);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_STALE, j.result);
  TEST_ASSERT_EQUAL_INT(0, a.st.count);
}

// A live sample arrives while restoring: the job plans again by itself and
// ends well, with the live sample intact.
void test_a_live_sample_during_a_sliced_restore_does_not_corrupt_it(void) {
  Ring src(TREND_CAPACITY);
  fill(src, BASE, BASE + 3999);
  const std::vector<uint8_t> b = serializeOf(src);

  Ring dst(TREND_CAPACITY);
  fill(dst, BASE + 4010, BASE + 4010, 700);
  TrendRestoreJob job;
  trend_restore_begin(&job, b.data(), b.size(), BASE + 4010, &dst.st, &dst.ev);
  int steps = 0;
  bool injected = false;
  while (trend_restore_step(&job) == TREND_JOB_MORE && steps++ < 100000) {
    if (!injected && job.stage >= 3) {  // already applying
      const TrendSample x = sampleAt(BASE + 4011, 700);
      TEST_ASSERT_TRUE(trend_store_record(&dst.st, BASE + 4011, &x));
      injected = true;
    }
  }
  TEST_ASSERT_TRUE(injected);
  TEST_ASSERT_EQUAL_INT(TREND_RESTORE_OK, job.result);
  TEST_ASSERT_EQUAL_INT16(val(BASE + 4011, TREND_AIR, 700),
                          trend_store_value(&dst.st, TREND_AIR, BASE + 4011));
  TEST_ASSERT_EQUAL_INT16(val(BASE + 4010, TREND_AIR, 700),
                          trend_store_value(&dst.st, TREND_AIR, BASE + 4010));
  assertSameSlots(src.st, dst.st, BASE, BASE + 3999);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_incremental_crc_equals_the_one_shot_crc_for_any_split);
  RUN_TEST(test_sliced_serialization_is_byte_identical_to_the_one_shot);
  RUN_TEST(test_a_24h_serialization_takes_many_bounded_steps);
  RUN_TEST(test_a_sample_between_serialization_steps_forces_a_restart);
  RUN_TEST(test_ser_begin_refuses_what_the_one_shot_refuses);
  RUN_TEST(test_sliced_restore_equals_the_one_shot_restore);
  RUN_TEST(test_a_24h_restore_takes_many_bounded_steps);
  RUN_TEST(test_sliced_restore_reports_each_rejection);
  RUN_TEST(test_a_live_sample_during_a_sliced_restore_does_not_corrupt_it);
  RUN_TEST(test_crc32_matches_the_ieee_check_value);
  RUN_TEST(test_max_bytes_for_24h_is_104224);
  RUN_TEST(test_header_layout_is_the_documented_one);
  RUN_TEST(test_series_are_planar_oldest_first_little_endian);
  RUN_TEST(test_serialize_refuses_nothing_to_save_or_no_room);
  RUN_TEST(test_serialize_refuses_slots_that_are_not_epochs);
  RUN_TEST(test_only_events_inside_the_stored_range_are_saved);
  RUN_TEST(test_roundtrip_restores_every_slot_and_event);
  RUN_TEST(test_validate_reports_the_header_fields);
  RUN_TEST(test_validate_rejects_bad_lengths);
  RUN_TEST(test_validate_rejects_bad_magic);
  RUN_TEST(test_validate_rejects_other_versions_even_with_a_valid_header_crc);
  RUN_TEST(test_validate_rejects_absurd_header_fields);
  RUN_TEST(test_validate_rejects_any_flipped_bit_in_header_or_payload);
  RUN_TEST(test_restore_of_a_corrupt_file_changes_nothing);
  RUN_TEST(test_a_file_from_the_future_is_rejected_with_a_one_slot_tolerance);
  RUN_TEST(test_the_power_off_gap_is_filled_with_no_data);
  RUN_TEST(test_live_samples_win_where_they_overlap_the_file);
  RUN_TEST(test_what_does_not_fit_is_dropped_from_the_old_side);
  RUN_TEST(test_a_file_that_no_longer_falls_in_the_ring_is_stale);
  RUN_TEST(test_a_gap_too_big_for_the_free_room_is_stale_too);
  RUN_TEST(test_file_events_go_before_the_live_ones_without_duplicating);
  RUN_TEST(test_events_older_than_the_restored_range_are_dropped);
  RUN_TEST(test_prepending_events_respects_the_ring_capacity);
  RUN_TEST(test_a_full_24h_ring_roundtrips_within_the_max_size);
  return UNITY_END();
}
