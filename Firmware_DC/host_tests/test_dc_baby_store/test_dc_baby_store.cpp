// Baby profiles, kept (baby_store.h): what is written, where and with which
// layout, and what comes back after a restart.
#include <cstring>
#include <memory>
#include <string>
#include <unity.h>

#include "baby_store.h"
#include "fake_baby_fs.h"
#include "fake_kv_store.h"

namespace {

const char NS[] = "mb_baby";
uint32_t g_now  = 0;
uint32_t now(void)
{
  return g_now;
}

constexpr uint32_t kDay    = 86400u;
constexpr uint32_t kEpoch0 = 1796000000u; // some day of 2026

struct Rig {
  FakeKvStore kv;
  FakeBabyFs fs;
  std::unique_ptr<BabyStore> store;

  Rig() { restart(); }
  // A start-up on what is stored.
  void restart()
  {
    store = std::make_unique<BabyStore>(kv, fs, now);
    store->init();
  }
  BabyStore &s() { return *store; }
};

struct Header {
  uint32_t writeIndex;
  uint32_t count;
};

Header headerOf(const FakeBabyFs &fs, const std::string &path)
{
  Header h;
  std::memcpy(&h, fs.files.at(path).data(), sizeof(h));
  return h;
}

} // namespace

void setUp(void)
{
  g_now = kEpoch0;
}
void tearDown(void) {}

void test_a_new_unit_is_empty(void)
{
  Rig r;
  BabyProfile slots[BABY_ACTIVE_SLOTS];
  r.s().getSlots(slots);
  for (const BabyProfile &p : slots) {
    TEST_ASSERT_FALSE(p.slotUsed);
  }
  TEST_ASSERT_EQUAL_UINT32(1, r.s().nextSeq());
  TEST_ASSERT_EQUAL_UINT32(0, r.s().activeSeq());
  TEST_ASSERT_EQUAL_UINT32(0, r.s().totalRegistered());
  TEST_ASSERT_NULL(r.s().currentOccupant());
  TEST_ASSERT_EQUAL(0, r.kv.writes); // a start-up writes nothing
  TEST_ASSERT_EQUAL(0, r.fs.writes);
}

void test_a_profile_is_stored_as_the_current_firmware_does(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Ana, Maria", 31);
  TEST_ASSERT_EQUAL_UINT32(1, seq);

  // nextSeq and the slot: a u32 and a blob that is the structure itself.
  TEST_ASSERT_TRUE(r.kv.has(NS, "nextSeq", FakeKvStore::Type::U32));
  TEST_ASSERT_EQUAL_UINT32(2, r.kv.valueOf<uint32_t>(NS, "nextSeq"));
  TEST_ASSERT_TRUE(r.kv.has(NS, "slot0", FakeKvStore::Type::Blob));
  TEST_ASSERT_EQUAL_UINT32(64, r.kv.entries.at({NS, "slot0"}).bytes.size());
  const BabyProfile stored = r.kv.valueOf<BabyProfile>(NS, "slot0");
  TEST_ASSERT_TRUE(stored.slotUsed);
  TEST_ASSERT_EQUAL_UINT32(1, stored.seq);
  TEST_ASSERT_EQUAL_STRING("Ana Maria", stored.name); // the comma is dropped
  TEST_ASSERT_EQUAL_UINT8(31, stored.gestWeeks);
  TEST_ASSERT_EQUAL_UINT32(kEpoch0, stored.admissionEpoch);
  TEST_ASSERT_EQUAL_UINT8(BABY_OUTCOME_UNKNOWN, stored.outcome);
  TEST_ASSERT_EQUAL_UINT32(1, r.s().totalRegistered());
  TEST_ASSERT_TRUE(r.s().attributesDirty());
}

void test_a_long_name_is_cut(void)
{
  Rig r;
  const uint32_t seq   = r.s().createProfile("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", 30);
  const BabyProfile *p = r.s().findBySeq(seq);
  TEST_ASSERT_NOT_NULL(p);
  TEST_ASSERT_EQUAL_UINT32(BABY_NAME_LEN - 1, strlen(p->name));
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOPQRSTUVW", p->name);
}

void test_the_profiles_come_back_after_a_restart(void)
{
  Rig r;
  r.s().createProfile("Uno", 30);
  const uint32_t two = r.s().createProfile("Dos", 34);
  r.s().recordWeight(two, 1850);
  r.s().setSex(two, BABY_SEX_FEMALE);
  r.s().setActiveSeq(two);

  r.restart();
  TEST_ASSERT_EQUAL_UINT32(3, r.s().nextSeq());
  TEST_ASSERT_EQUAL_UINT32(two, r.s().activeSeq());
  const BabyProfile *p = r.s().findBySeq(two);
  TEST_ASSERT_NOT_NULL(p);
  TEST_ASSERT_EQUAL_STRING("Dos", p->name);
  TEST_ASSERT_EQUAL_UINT16(1850, p->weightGrams);
  TEST_ASSERT_EQUAL_UINT8(BABY_SEX_FEMALE, p->sex);
  TEST_ASSERT_EQUAL_PTR(p, r.s().currentOccupant());
  TEST_ASSERT_NOT_NULL(r.s().findBySeq(1));
}

void test_a_lost_write_of_next_seq_never_repeats_a_kept_seq(void)
{
  // The write of nextSeq failed and the one of the slot did not: what is read
  // back after a restart is the nextSeq of before.
  Rig r;
  r.s().createProfile("Uno", 30);
  const uint32_t two = r.s().createProfile("Dos", 34);
  r.kv.setU32(NS, "nextSeq", two);

  r.restart();
  TEST_ASSERT_EQUAL_UINT32(two + 1, r.s().nextSeq());
  const uint32_t three = r.s().createProfile("Tres", 32);
  TEST_ASSERT_EQUAL_UINT32(two + 1, three);
  TEST_ASSERT_EQUAL_STRING("Dos", r.s().findBySeq(two)->name);
}

void test_a_slot_of_another_size_starts_empty(void)
{
  Rig r;
  uint8_t old_layout[60] = {1, 0, 0, 0, 7};
  r.kv.putBlob(NS, "slot1", old_layout, sizeof(old_layout));
  uint8_t larger[80] = {1};
  r.kv.putBlob(NS, "slot2", larger, sizeof(larger));
  r.restart();
  BabyProfile slots[BABY_ACTIVE_SLOTS];
  r.s().getSlots(slots);
  TEST_ASSERT_FALSE(slots[1].slotUsed);
  TEST_ASSERT_FALSE(slots[2].slotUsed);
  TEST_ASSERT_EQUAL_UINT32(2, r.s().stats().slots_reset);
}

void test_a_weight_is_stored_once(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Bebe", 32);
  TEST_ASSERT_TRUE(r.s().recordWeight(seq, 1500));
  TEST_ASSERT_TRUE(r.fs.has("/weight_active/1.bin"));
  TEST_ASSERT_EQUAL_UINT32(8 + 6, r.fs.sizeOf("/weight_active/1.bin"));
  Header h = headerOf(r.fs, "/weight_active/1.bin");
  TEST_ASSERT_EQUAL_UINT32(1, h.writeIndex);
  TEST_ASSERT_EQUAL_UINT32(1, h.count);
  // The point: timestamp and grams, as baby_weight_point_decode reads them.
  uint32_t ts = 0;
  uint16_t grams = 0;
  baby_weight_point_decode(r.fs.files.at("/weight_active/1.bin").data() + 8, &ts, &grams);
  TEST_ASSERT_EQUAL_UINT32(kEpoch0, ts);
  TEST_ASSERT_EQUAL_UINT16(1500, grams);

  // The same weight again: the slot keeps it, the curve does not grow.
  TEST_ASSERT_TRUE(r.s().recordWeight(seq, 1500));
  TEST_ASSERT_EQUAL_UINT32(8 + 6, r.fs.sizeOf("/weight_active/1.bin"));
  // Another one does.
  TEST_ASSERT_TRUE(r.s().recordWeight(seq, 1520));
  TEST_ASSERT_EQUAL_UINT32(8 + 12, r.fs.sizeOf("/weight_active/1.bin"));
  TEST_ASSERT_EQUAL_UINT16(1520, r.s().findBySeq(seq)->weightGrams);
  TEST_ASSERT_EQUAL(0, r.fs.openHandles());
}

void test_skip_and_an_unknown_baby_store_nothing(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Bebe", 32);
  const int kv_before = r.kv.writes;
  TEST_ASSERT_TRUE(r.s().recordWeight(seq, 0)); // SKIP
  TEST_ASSERT_FALSE(r.s().recordWeight(99, 1500));
  TEST_ASSERT_EQUAL(kv_before, r.kv.writes);
  TEST_ASSERT_EQUAL(0, r.fs.writes);
  TEST_ASSERT_EQUAL_UINT16(0, r.s().findBySeq(seq)->weightGrams);
}

void test_a_discharge_moves_the_profile_to_the_history(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Alta", 33);
  r.s().recordWeight(seq, 2100);
  r.s().setActiveSeq(seq);
  g_now = kEpoch0 + 5 * kDay;
  TEST_ASSERT_TRUE(r.s().discharge(seq, BABY_OUTCOME_SURVIVED, BABY_CAUSE_UNKNOWN));

  // The slot is free and its key is gone; nobody is in charge.
  TEST_ASSERT_NULL(r.s().findBySeq(seq));
  TEST_ASSERT_FALSE(r.kv.hasKey(NS, "slot0"));
  TEST_ASSERT_EQUAL_UINT32(0, r.s().activeSeq());
  TEST_ASSERT_EQUAL_UINT32(0, r.kv.valueOf<uint32_t>(NS, "activeSeq"));
  // One record in the audit log, and the curve in the archive.
  TEST_ASSERT_EQUAL_UINT32(8 + BABY_HISTORY_RECORD_SIZE, r.fs.sizeOf("/baby_history.log"));
  Header h = headerOf(r.fs, "/baby_history.log");
  TEST_ASSERT_EQUAL_UINT32(1, h.writeIndex);
  TEST_ASSERT_EQUAL_UINT32(1, h.count);
  TEST_ASSERT_FALSE(r.fs.has("/weight_active/1.bin"));
  TEST_ASSERT_TRUE(r.fs.has("/weight_archive/1.bin"));
  TEST_ASSERT_EQUAL(1, r.s().archivedCurves());
  TEST_ASSERT_EQUAL_UINT32(14, r.s().archivedBytes());

  BabyProfile page[10];
  uint32_t total = 0;
  TEST_ASSERT_EQUAL_UINT32(1, r.s().readHistoryPage(0, 10, page, &total));
  TEST_ASSERT_EQUAL_UINT32(1, total);
  TEST_ASSERT_EQUAL_UINT32(seq, page[0].seq);
  TEST_ASSERT_EQUAL_STRING("Alta", page[0].name);
  TEST_ASSERT_EQUAL_UINT8(BABY_OUTCOME_SURVIVED, page[0].outcome);
  TEST_ASSERT_EQUAL_UINT32(kEpoch0 + 5 * kDay, page[0].dischargeEpoch);
  TEST_ASSERT_EQUAL_UINT16(2100, page[0].weightGrams);

  // Still readable after a restart, curve included.
  r.restart();
  TEST_ASSERT_EQUAL(1, r.s().archivedCurves());
  BabyWeightPoint pts[BABY_WEIGHT_HISTORY_MAX_OUT];
  TEST_ASSERT_EQUAL_UINT32(1, r.s().readWeightHistory(seq, pts, BABY_WEIGHT_HISTORY_MAX_OUT));
  TEST_ASSERT_EQUAL_UINT16(2100, pts[0].weightGrams);
  TEST_ASSERT_FALSE(r.s().discharge(seq, BABY_OUTCOME_SURVIVED, 0)); // no longer in a slot
  TEST_ASSERT_EQUAL(0, r.fs.openHandles());
}

void test_a_fourth_baby_evicts_the_oldest_that_is_not_in_charge(void)
{
  Rig r;
  const uint32_t a = r.s().createProfile("A", 30);
  const uint32_t b = r.s().createProfile("B", 30);
  const uint32_t c = r.s().createProfile("C", 30);
  r.s().setActiveSeq(a); // the oldest is being treated: protected
  const uint32_t d = r.s().createProfile("D", 30);
  TEST_ASSERT_EQUAL_UINT32(4, d);
  TEST_ASSERT_NOT_NULL(r.s().findBySeq(a));
  TEST_ASSERT_NULL(r.s().findBySeq(b)); // the oldest of the others went
  TEST_ASSERT_NOT_NULL(r.s().findBySeq(c));
  TEST_ASSERT_NOT_NULL(r.s().findBySeq(d));
  TEST_ASSERT_EQUAL_UINT32(1, r.s().stats().archived);

  BabyProfile page[10];
  uint32_t total = 0;
  TEST_ASSERT_EQUAL_UINT32(1, r.s().readHistoryPage(0, 10, page, &total));
  TEST_ASSERT_EQUAL_UINT32(b, page[0].seq);
  TEST_ASSERT_EQUAL_UINT8(BABY_OUTCOME_UNKNOWN, page[0].outcome); // evicted, not discharged
  TEST_ASSERT_EQUAL_UINT32(a, r.s().activeSeq());
}

void test_the_history_is_read_by_pages_newest_first(void)
{
  Rig r;
  for (int i = 0; i < 12; i++) {
    const uint32_t seq = r.s().createProfile("N", 30);
    r.s().discharge(seq, BABY_OUTCOME_TRANSFERRED, 0);
  }
  BabyProfile page[10];
  uint32_t total = 0;
  TEST_ASSERT_EQUAL_UINT32(10, r.s().readHistoryPage(0, 10, page, &total));
  TEST_ASSERT_EQUAL_UINT32(12, total);
  TEST_ASSERT_EQUAL_UINT32(12, page[0].seq);
  TEST_ASSERT_EQUAL_UINT32(3, page[9].seq);
  TEST_ASSERT_EQUAL_UINT32(2, r.s().readHistoryPage(1, 10, page, &total));
  TEST_ASSERT_EQUAL_UINT32(2, page[0].seq);
  TEST_ASSERT_EQUAL_UINT32(1, page[1].seq);
  TEST_ASSERT_EQUAL_UINT32(0, r.s().readHistoryPage(2, 10, page, &total));
  TEST_ASSERT_EQUAL_UINT32(12, total);
}

void test_a_full_audit_log_overwrites_the_oldest_with_its_curve(void)
{
  Rig r;
  const uint32_t first = r.s().createProfile("Primero", 30);
  r.s().recordWeight(first, 1000);
  r.s().discharge(first, BABY_OUTCOME_SURVIVED, 0);
  TEST_ASSERT_TRUE(r.fs.has("/weight_archive/1.bin"));
  for (uint32_t i = 1; i < BABY_HISTORY_CAP; i++) {
    r.s().discharge(r.s().createProfile("N", 30), BABY_OUTCOME_SURVIVED, 0);
  }
  TEST_ASSERT_EQUAL_UINT32(8 + BABY_HISTORY_CAP * BABY_HISTORY_RECORD_SIZE,
                           r.fs.sizeOf("/baby_history.log"));
  TEST_ASSERT_TRUE(r.fs.has("/weight_archive/1.bin")); // exactly full: nothing lost yet

  const uint32_t last = r.s().createProfile("Ultimo", 30);
  r.s().discharge(last, BABY_OUTCOME_SURVIVED, 0);
  // The file does not grow, the first record is gone and so is its curve.
  TEST_ASSERT_EQUAL_UINT32(8 + BABY_HISTORY_CAP * BABY_HISTORY_RECORD_SIZE,
                           r.fs.sizeOf("/baby_history.log"));
  TEST_ASSERT_FALSE(r.fs.has("/weight_archive/1.bin"));
  TEST_ASSERT_EQUAL(0, r.s().archivedCurves());
  BabyProfile page[10];
  uint32_t total = 0;
  r.s().readHistoryPage(0, 10, page, &total);
  TEST_ASSERT_EQUAL_UINT32(BABY_HISTORY_CAP, total);
  TEST_ASSERT_EQUAL_UINT32(last, page[0].seq);
  r.s().readHistoryPage(BABY_HISTORY_CAP / 10 - 1, 10, page, &total);
  TEST_ASSERT_EQUAL_UINT32(2, page[9].seq); // the oldest left
  // A restart takes the full log as its own.
  r.restart();
  TEST_ASSERT_EQUAL_UINT32(0, r.s().stats().history_resets);
}

void test_the_archive_makes_room_by_dropping_the_oldest_curve(void)
{
  Rig r;
  // Baby 1, archived with its record and a small curve.
  const uint32_t one = r.s().createProfile("Uno", 30);
  r.s().recordWeight(one, 1500);
  r.s().discharge(one, BABY_OUTCOME_SURVIVED, 0);
  // A curve archived by an earlier life of the unit (seq 2, no record), that
  // brings the archive near the budget.
  r.fs.files["/weight_archive/2.bin"].assign(599u * 1024u, 0);
  r.restart();
  TEST_ASSERT_EQUAL(2, r.s().archivedCurves());
  TEST_ASSERT_EQUAL_UINT32(3, r.s().nextSeq()); // above the archived curve

  // A curve of 100 points (608 bytes) still fits.
  uint32_t seq = r.s().createProfile("Cabe", 30);
  TEST_ASSERT_EQUAL_UINT32(3, seq);
  for (uint16_t g = 0; g < 100; g++) {
    r.s().recordWeight(seq, static_cast<uint16_t>(1500 + g));
  }
  r.s().discharge(seq, BABY_OUTCOME_SURVIVED, 0);
  TEST_ASSERT_EQUAL_UINT32(0, r.s().stats().budget_evictions);
  TEST_ASSERT_EQUAL(3, r.s().archivedCurves());

  // A second one does not: the oldest curves (the lowest seq) go until it
  // fits, 1 and then 2.
  seq = r.s().createProfile("No cabe", 30);
  for (uint16_t g = 0; g < 100; g++) {
    r.s().recordWeight(seq, static_cast<uint16_t>(1500 + g));
  }
  r.s().discharge(seq, BABY_OUTCOME_SURVIVED, 0);
  TEST_ASSERT_EQUAL_UINT32(2, r.s().stats().budget_evictions);
  TEST_ASSERT_FALSE(r.fs.has("/weight_archive/1.bin"));
  TEST_ASSERT_FALSE(r.fs.has("/weight_archive/2.bin"));
  TEST_ASSERT_TRUE(r.fs.has("/weight_archive/3.bin"));
  TEST_ASSERT_TRUE(r.fs.has("/weight_archive/4.bin"));
  // The audit record of baby 1 is marked as not valid: it no longer shows.
  BabyProfile page[10];
  uint32_t total = 0;
  TEST_ASSERT_EQUAL_UINT32(2, r.s().readHistoryPage(0, 10, page, &total));
  TEST_ASSERT_EQUAL_UINT32(2, total);
  TEST_ASSERT_EQUAL_UINT32(4, page[0].seq);
  TEST_ASSERT_EQUAL_UINT32(3, page[1].seq);
}

// A reset in the middle of a discharge: the record and the curve are in the
// history, the slot still holds the baby. The stay goes on, whole.
void test_a_discharge_cut_by_a_reset_is_put_back(void)
{
  for (int variant = 0; variant < 2; variant++) {
    Rig r;
    const uint32_t seq = r.s().createProfile("Corte", 32);
    r.s().recordWeight(seq, 1500);
    r.s().recordWeight(seq, 1520);
    r.s().setActiveSeq(seq);
    const auto nvs_before = r.kv.entries; // what NVS held before the discharge
    r.s().discharge(seq, BABY_OUTCOME_SURVIVED, 0);
    r.kv.entries = nvs_before; // the slot was never freed
    if (variant == 1) {
      // Cut before the curve was moved: it is still among the active ones.
      r.fs.rename("/weight_archive/1.bin", "/weight_active/1.bin");
    }
    r.restart();
    TEST_ASSERT_EQUAL_UINT32(1, r.s().stats().repaired);
    TEST_ASSERT_NOT_NULL(r.s().findBySeq(seq));
    TEST_ASSERT_EQUAL_UINT32(seq, r.s().activeSeq());
    TEST_ASSERT_TRUE(r.fs.has("/weight_active/1.bin"));
    TEST_ASSERT_FALSE(r.fs.has("/weight_archive/1.bin"));
    TEST_ASSERT_EQUAL(0, r.s().archivedCurves());
    BabyProfile page[10];
    uint32_t total = 0;
    TEST_ASSERT_EQUAL_UINT32(0, r.s().readHistoryPage(0, 10, page, &total));
    TEST_ASSERT_EQUAL_UINT32(2, r.s().nextSeq());

    // The stay goes on and ends with one record and the whole curve.
    r.s().recordWeight(seq, 1540);
    r.s().discharge(seq, BABY_OUTCOME_SURVIVED, 0);
    TEST_ASSERT_EQUAL_UINT32(1, r.s().readHistoryPage(0, 10, page, &total));
    TEST_ASSERT_EQUAL_UINT32(1, total);
    BabyWeightPoint pts[BABY_WEIGHT_HISTORY_MAX_OUT];
    TEST_ASSERT_EQUAL_UINT32(3, r.s().readWeightHistory(seq, pts, BABY_WEIGHT_HISTORY_MAX_OUT));
    // A later start-up repairs nothing more.
    r.restart();
    TEST_ASSERT_EQUAL_UINT32(0, r.s().stats().repaired);
  }
}

// nextSeq lost and the profile archived before the restart: the next baby
// does not take its seq.
void test_a_lost_write_of_next_seq_never_repeats_an_archived_seq(void)
{
  Rig r;
  const uint32_t one = r.s().createProfile("Uno", 30);
  r.s().recordWeight(one, 1500);
  r.s().discharge(one, BABY_OUTCOME_SURVIVED, 0);
  r.kv.setU32(NS, "nextSeq", one); // as if its write had failed
  r.restart();
  TEST_ASSERT_EQUAL_UINT32(one + 1, r.s().createProfile("Dos", 30));
  // Without a curve, the newest record of the history is enough.
  Rig q;
  const uint32_t a = q.s().createProfile("A", 30);
  q.s().discharge(a, BABY_OUTCOME_SURVIVED, 0);
  q.kv.setU32(NS, "nextSeq", a);
  q.restart();
  TEST_ASSERT_EQUAL_UINT32(a + 1, q.s().nextSeq());
}

// A damaged header is not followed; a page beyond any record is empty.
void test_damaged_headers_and_absurd_pages(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Bebe", 30);
  r.s().recordWeight(seq, 1500);
  // The curve says 5000 points: more than it may hold.
  Header bad = {7, 5000};
  std::memcpy(r.fs.files["/weight_active/1.bin"].data(), &bad, sizeof(bad));
  BabyWeightPoint pts[BABY_WEIGHT_HISTORY_MAX_OUT];
  TEST_ASSERT_EQUAL_UINT32(0, r.s().readWeightHistory(seq, pts, BABY_WEIGHT_HISTORY_MAX_OUT));
  TEST_ASSERT_EQUAL_UINT32(1, r.s().stats().bad_headers);
  // A new weight starts the curve again instead of growing the file.
  r.s().recordWeight(seq, 1600);
  Header h = headerOf(r.fs, "/weight_active/1.bin");
  TEST_ASSERT_EQUAL_UINT32(1, h.count);
  TEST_ASSERT_EQUAL_UINT32(1, r.s().readWeightHistory(seq, pts, BABY_WEIGHT_HISTORY_MAX_OUT));

  r.s().discharge(seq, BABY_OUTCOME_SURVIVED, 0);
  BabyProfile page[10];
  uint32_t total = 0;
  TEST_ASSERT_EQUAL_UINT32(1, r.s().readHistoryPage(0, 10, page, &total));
  // 429496730 * 10 wraps round to page 0 in 32 bits.
  TEST_ASSERT_EQUAL_UINT32(0, r.s().readHistoryPage(429496730u, 10, page, &total));
  TEST_ASSERT_EQUAL_UINT32(0, r.s().readHistoryPage(0, 0, page, &total));
}

// The index of archived curves holds 128: the oldest curve goes before a
// new one would be left out of it.
void test_a_full_index_of_curves_drops_the_oldest(void)
{
  Rig r;
  for (int i = 0; i < 129; i++) {
    const uint32_t seq = r.s().createProfile("N", 30);
    r.s().recordWeight(seq, 1500);
    r.s().discharge(seq, BABY_OUTCOME_SURVIVED, 0);
  }
  TEST_ASSERT_EQUAL(128, r.s().archivedCurves());
  TEST_ASSERT_FALSE(r.fs.has("/weight_archive/1.bin"));
  TEST_ASSERT_TRUE(r.fs.has("/weight_archive/2.bin"));
  TEST_ASSERT_TRUE(r.fs.has("/weight_archive/129.bin"));
  TEST_ASSERT_EQUAL_UINT32(1, r.s().stats().budget_evictions);
  // The record of the baby whose curve went stays in the history.
  BabyProfile page[10];
  uint32_t total = 0;
  r.s().readHistoryPage(0, 10, page, &total);
  TEST_ASSERT_EQUAL_UINT32(129, total);
  // More files than the index (an earlier life): it keeps the newest.
  r.fs.files["/weight_archive/1.bin"].assign(14, 0);
  r.restart();
  TEST_ASSERT_EQUAL(128, r.s().archivedCurves());
  TEST_ASSERT_EQUAL_UINT32(14u * 128u, r.s().archivedBytes());
}

void test_an_audit_log_of_another_layout_is_dropped(void)
{
  Rig r;
  // Three records of 55 bytes (an older layout), and a curve only they reach.
  std::vector<uint8_t> log(8 + 3 * BABY_HISTORY_RECORD_SIZE_LEGACY_V1, 1);
  const Header h = {3, 3};
  std::memcpy(log.data(), &h, sizeof(h));
  r.fs.files["/baby_history.log"] = log;
  r.fs.mkdir("/weight_archive");
  r.fs.files["/weight_archive/7.bin"].assign(14, 0);
  r.restart();
  TEST_ASSERT_EQUAL_UINT32(1, r.s().stats().history_resets);
  TEST_ASSERT_FALSE(r.fs.has("/baby_history.log"));
  TEST_ASSERT_FALSE(r.fs.has("/weight_archive/7.bin"));
  TEST_ASSERT_EQUAL(0, r.s().archivedCurves());
  // And a new one starts clean.
  r.s().discharge(r.s().createProfile("Nuevo", 30), BABY_OUTCOME_SURVIVED, 0);
  TEST_ASSERT_EQUAL_UINT32(8 + BABY_HISTORY_RECORD_SIZE, r.fs.sizeOf("/baby_history.log"));
}

void test_the_weight_curve_counts_days_from_the_admission(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Curva", 30);
  r.s().recordWeight(seq, 1500);
  g_now = kEpoch0 + 2 * kDay + 100;
  r.s().recordWeight(seq, 1540);
  g_now = kEpoch0 + 9 * kDay;
  r.s().recordWeight(seq, 1700);
  BabyWeightPoint pts[BABY_WEIGHT_HISTORY_MAX_OUT];
  TEST_ASSERT_EQUAL_UINT32(3, r.s().readWeightHistory(seq, pts, BABY_WEIGHT_HISTORY_MAX_OUT));
  TEST_ASSERT_EQUAL_UINT16(0, pts[0].dayOffset);
  TEST_ASSERT_EQUAL_UINT16(2, pts[1].dayOffset);
  TEST_ASSERT_EQUAL_UINT16(9, pts[2].dayOffset);
  TEST_ASSERT_EQUAL_UINT16(1700, pts[2].weightGrams);
  TEST_ASSERT_EQUAL_UINT32(0, r.s().readWeightHistory(55, pts, BABY_WEIGHT_HISTORY_MAX_OUT));
}

void test_a_point_without_a_clock_is_not_the_base_of_the_days(void)
{
  Rig r;
  g_now = 0; // the clock was never set
  const uint32_t seq = r.s().createProfile("Sin hora", 30);
  r.s().recordWeight(seq, 1500);
  g_now = kEpoch0;
  r.s().recordWeight(seq, 1510);
  g_now = kEpoch0 + 3 * kDay;
  r.s().recordWeight(seq, 1600);
  BabyWeightPoint pts[BABY_WEIGHT_HISTORY_MAX_OUT];
  TEST_ASSERT_EQUAL_UINT32(3, r.s().readWeightHistory(seq, pts, BABY_WEIGHT_HISTORY_MAX_OUT));
  TEST_ASSERT_EQUAL_UINT16(0, pts[0].dayOffset);
  TEST_ASSERT_EQUAL_UINT16(0, pts[1].dayOffset);
  TEST_ASSERT_EQUAL_UINT16(3, pts[2].dayOffset);
  uint16_t age = 0;
  TEST_ASSERT_FALSE(r.s().deriveAgeDays(seq, &age)); // admission date unknown
}

void test_a_long_curve_is_thinned(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Larga", 30);
  for (uint16_t i = 0; i < 120; i++) {
    g_now = kEpoch0 + i * kDay;
    r.s().recordWeight(seq, static_cast<uint16_t>(1000 + i));
  }
  BabyWeightPoint pts[BABY_WEIGHT_HISTORY_MAX_OUT];
  const uint32_t n = r.s().readWeightHistory(seq, pts, 1000); // asks for too many
  TEST_ASSERT_EQUAL_UINT32(BABY_WEIGHT_HISTORY_MAX_OUT, n);
  TEST_ASSERT_EQUAL_UINT16(1000, pts[0].weightGrams);
  TEST_ASSERT_EQUAL_UINT16(1119, pts[n - 1].weightGrams);
  TEST_ASSERT_EQUAL_UINT16(119, pts[n - 1].dayOffset);
}

void test_the_age_comes_from_the_admission(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Edad", 30);
  g_now = kEpoch0 + 4 * kDay + 3600;
  uint16_t age = 99;
  TEST_ASSERT_TRUE(r.s().deriveAgeDays(seq, &age));
  TEST_ASSERT_EQUAL_UINT16(4, age);
  TEST_ASSERT_FALSE(r.s().deriveAgeDays(42, &age));
}

void test_kangaroo_and_sex(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Canguro", 30);
  g_now = kEpoch0 + 1000;
  TEST_ASSERT_TRUE(r.s().recordKangaroo(seq));
  TEST_ASSERT_TRUE(r.s().recordKangaroo(seq));
  TEST_ASSERT_EQUAL_UINT16(2, r.s().findBySeq(seq)->kangarooCount);
  TEST_ASSERT_EQUAL_UINT32(kEpoch0 + 1000, r.s().findBySeq(seq)->lastKangarooEpoch);
  TEST_ASSERT_FALSE(r.s().recordKangaroo(9));

  TEST_ASSERT_TRUE(r.s().setSex(seq, BABY_SEX_MALE));
  const int writes = r.kv.writes;
  TEST_ASSERT_TRUE(r.s().setSex(seq, BABY_SEX_MALE)); // a repeat: no write
  TEST_ASSERT_EQUAL(writes, r.kv.writes);
  TEST_ASSERT_TRUE(r.s().setSex(seq, 77)); // not a sex: unknown
  TEST_ASSERT_EQUAL_UINT8(BABY_SEX_UNKNOWN, r.s().findBySeq(seq)->sex);
  TEST_ASSERT_FALSE(r.s().setSex(9, BABY_SEX_MALE));
  // Stored: it comes back.
  r.restart();
  TEST_ASSERT_EQUAL_UINT16(2, r.s().findBySeq(seq)->kangarooCount);
}

void test_the_minutes_of_therapy_add_up_and_saturate(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Minutos", 30);
  TEST_ASSERT_TRUE(r.s().addPhototherapyMinutes(seq, 90));
  TEST_ASSERT_TRUE(r.s().addPhototherapyMinutes(seq, 30));
  TEST_ASSERT_TRUE(r.s().addThermoMinutes(seq, 600));
  TEST_ASSERT_TRUE(r.s().addHumidityMinutes(seq, 45));
  const int writes = r.kv.writes;
  TEST_ASSERT_TRUE(r.s().addHumidityMinutes(seq, 0)); // nothing to add: no write
  TEST_ASSERT_EQUAL(writes, r.kv.writes);
  TEST_ASSERT_FALSE(r.s().addThermoMinutes(8, 5));
  r.restart();
  const BabyProfile *p = r.s().findBySeq(seq);
  TEST_ASSERT_EQUAL_UINT32(120, p->phototherapyMinutes);
  TEST_ASSERT_EQUAL_UINT32(600, p->thermoMinutes);
  TEST_ASSERT_EQUAL_UINT32(45, p->humidityMinutes);
  TEST_ASSERT_TRUE(r.s().addThermoMinutes(seq, 0xFFFFFFF0u));
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, r.s().findBySeq(seq)->thermoMinutes);
}

void test_wipe_all_leaves_a_new_unit(void)
{
  Rig r;
  for (int i = 0; i < 40; i++) { // more curves than one batch of the wipe
    const uint32_t seq = r.s().createProfile("W", 30);
    r.s().recordWeight(seq, 1500);
    r.s().discharge(seq, BABY_OUTCOME_SURVIVED, 0);
  }
  const uint32_t stays = r.s().createProfile("Activo", 30);
  r.s().recordWeight(stays, 1500);
  r.s().setActiveSeq(stays);
  r.kv.putU8("mb_cfg", "other", 7); // something of the unit that is not a baby

  const int removed = r.s().wipeAll();
  TEST_ASSERT_EQUAL(42, removed); // the log, 40 archived curves and the active one
  TEST_ASSERT_FALSE(r.fs.has("/baby_history.log"));
  TEST_ASSERT_EQUAL(0, r.fs.countIn("/weight_archive"));
  TEST_ASSERT_EQUAL(0, r.fs.countIn("/weight_active"));
  TEST_ASSERT_FALSE(r.kv.hasKey(NS, "slot0"));
  TEST_ASSERT_FALSE(r.kv.hasKey(NS, "nextSeq"));
  TEST_ASSERT_TRUE(r.kv.hasKey("mb_cfg", "other"));
  TEST_ASSERT_EQUAL_UINT32(1, r.s().nextSeq());
  TEST_ASSERT_EQUAL_UINT32(0, r.s().activeSeq());
  TEST_ASSERT_NULL(r.s().currentOccupant());
  TEST_ASSERT_NULL(r.s().telemetryProfile());
  // And it works again from there.
  TEST_ASSERT_EQUAL_UINT32(1, r.s().createProfile("Otra vez", 30));
}

void test_failures_are_counted(void)
{
  Rig r;
  r.kv.fail_writes = true;
  const uint32_t seq = r.s().createProfile("Sin NVS", 30);
  TEST_ASSERT_EQUAL_UINT32(1, seq); // as the current firmware: answered anyway
  TEST_ASSERT_EQUAL_UINT32(2, r.s().stats().kv_errors); // nextSeq and the slot
  r.kv.fail_writes = false;

  r.fs.fail_open = true;
  r.s().recordWeight(seq, 1500);
  TEST_ASSERT_EQUAL_UINT32(1, r.s().stats().fs_errors);
  TEST_ASSERT_EQUAL_UINT16(1500, r.s().findBySeq(seq)->weightGrams); // the slot has it
  r.fs.fail_open = false;

  r.fs.fail_write = true;
  r.s().recordWeight(seq, 1600);
  TEST_ASSERT_GREATER_THAN_UINT32(1, r.s().stats().fs_errors);
  TEST_ASSERT_EQUAL(0, r.fs.openHandles());
}

void test_the_events_for_the_cloud_are_queued_in_order(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Nube", 30);
  BabyCloudEvent e;
  TEST_ASSERT_FALSE(r.s().peekCloudEvent(&e)); // an admission is an attribute, not an event
  r.s().recordWeight(seq, 1500);
  r.s().recordKangaroo(seq);
  r.s().discharge(seq, BABY_OUTCOME_DECEASED, BABY_CAUSE_SEPSIS_INFECTION);
  TEST_ASSERT_TRUE(r.s().peekCloudEvent(&e));
  TEST_ASSERT_EQUAL_UINT8(BABY_EVT_WEIGHT, e.type);
  TEST_ASSERT_EQUAL_UINT16(1500, e.weightGrams);
  r.s().popCloudEvent();
  TEST_ASSERT_TRUE(r.s().peekCloudEvent(&e));
  TEST_ASSERT_EQUAL_UINT8(BABY_EVT_KANGAROO, e.type);
  r.s().popCloudEvent();
  TEST_ASSERT_TRUE(r.s().peekCloudEvent(&e));
  TEST_ASSERT_EQUAL_UINT8(BABY_EVT_DISCHARGE, e.type);
  TEST_ASSERT_EQUAL_UINT8(BABY_OUTCOME_DECEASED, e.profile.outcome);
  TEST_ASSERT_EQUAL_UINT8(BABY_CAUSE_SEPSIS_INFECTION, e.profile.cause);
  r.s().popCloudEvent();
  TEST_ASSERT_FALSE(r.s().peekCloudEvent(&e));
  // The record that left is still what telemetry publishes.
  TEST_ASSERT_NOT_NULL(r.s().telemetryProfile());
  TEST_ASSERT_EQUAL_UINT32(seq, r.s().telemetryProfile()->seq);
  TEST_ASSERT_NULL(r.s().currentOccupant());
}

void test_a_full_queue_drops_the_oldest_event(void)
{
  Rig r;
  const uint32_t seq = r.s().createProfile("Cola", 30);
  for (uint16_t i = 0; i < 10; i++) {
    r.s().recordWeight(seq, static_cast<uint16_t>(1000 + i));
  }
  TEST_ASSERT_EQUAL_UINT32(2, r.s().stats().cloud_dropped);
  BabyCloudEvent e;
  TEST_ASSERT_TRUE(r.s().peekCloudEvent(&e));
  TEST_ASSERT_EQUAL_UINT16(1002, e.weightGrams); // the two oldest are gone
}

// A log whose size matches its count but whose header the writes refuse
// (writeIndex past count before the log is full) is dropped at start-up:
// kept, no record would ever be written again.
void test_a_log_the_writes_refuse_is_dropped_at_start_up(void)
{
  Rig r;
  std::vector<uint8_t> log(8 + 3 * BABY_HISTORY_RECORD_SIZE, 0);
  const Header h = {5, 3};
  std::memcpy(log.data(), &h, sizeof(h));
  r.fs.files["/baby_history.log"] = log;
  r.restart();
  TEST_ASSERT_EQUAL_UINT32(1, r.s().stats().history_resets);
  r.s().discharge(r.s().createProfile("Nuevo", 30), BABY_OUTCOME_SURVIVED, 0);
  BabyProfile page[10];
  uint32_t total = 0;
  TEST_ASSERT_EQUAL_UINT32(1, r.s().readHistoryPage(0, 10, page, &total));
  TEST_ASSERT_EQUAL_UINT32(0, r.s().stats().bad_headers);
}

// An archived curve named 4294967295 must not wrap the next seq to 0
// ("no profile").
void test_a_saturated_seq_never_wraps_the_next_one_to_zero(void)
{
  Rig r;
  r.fs.mkdir("/weight_archive");
  r.fs.files["/weight_archive/4294967295.bin"].assign(14, 0);
  r.restart();
  TEST_ASSERT_NOT_EQUAL(0, r.s().createProfile("Nuevo", 30));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_a_new_unit_is_empty);
  RUN_TEST(test_a_profile_is_stored_as_the_current_firmware_does);
  RUN_TEST(test_a_long_name_is_cut);
  RUN_TEST(test_the_profiles_come_back_after_a_restart);
  RUN_TEST(test_a_lost_write_of_next_seq_never_repeats_a_kept_seq);
  RUN_TEST(test_a_slot_of_another_size_starts_empty);
  RUN_TEST(test_a_weight_is_stored_once);
  RUN_TEST(test_skip_and_an_unknown_baby_store_nothing);
  RUN_TEST(test_a_discharge_moves_the_profile_to_the_history);
  RUN_TEST(test_a_fourth_baby_evicts_the_oldest_that_is_not_in_charge);
  RUN_TEST(test_the_history_is_read_by_pages_newest_first);
  RUN_TEST(test_a_full_audit_log_overwrites_the_oldest_with_its_curve);
  RUN_TEST(test_the_archive_makes_room_by_dropping_the_oldest_curve);
  RUN_TEST(test_a_discharge_cut_by_a_reset_is_put_back);
  RUN_TEST(test_a_lost_write_of_next_seq_never_repeats_an_archived_seq);
  RUN_TEST(test_damaged_headers_and_absurd_pages);
  RUN_TEST(test_a_full_index_of_curves_drops_the_oldest);
  RUN_TEST(test_a_log_the_writes_refuse_is_dropped_at_start_up);
  RUN_TEST(test_a_saturated_seq_never_wraps_the_next_one_to_zero);
  RUN_TEST(test_an_audit_log_of_another_layout_is_dropped);
  RUN_TEST(test_the_weight_curve_counts_days_from_the_admission);
  RUN_TEST(test_a_point_without_a_clock_is_not_the_base_of_the_days);
  RUN_TEST(test_a_long_curve_is_thinned);
  RUN_TEST(test_the_age_comes_from_the_admission);
  RUN_TEST(test_kangaroo_and_sex);
  RUN_TEST(test_the_minutes_of_therapy_add_up_and_saturate);
  RUN_TEST(test_wipe_all_leaves_a_new_unit);
  RUN_TEST(test_failures_are_counted);
  RUN_TEST(test_the_events_for_the_cloud_are_queued_in_order);
  RUN_TEST(test_a_full_queue_drops_the_oldest_event);
  return UNITY_END();
}
