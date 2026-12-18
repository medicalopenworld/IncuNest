// Firmware update over ThingsBoard, pure part (E1.3, step 5).
#include <unity.h>

#include <string.h>

#include "tb_ota.h"

void setUp(void) {}
void tearDown(void) {}

static const char kSum[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

static TbFwInfo info(const char *title, const char *version, uint32_t size)
{
  TbFwInfo i = {};
  i.present  = true;
  strcpy(i.title, title);
  strcpy(i.version, version);
  i.size = size;
  strcpy(i.checksum, kSum);
  i.algo = TbFwAlgo::Sha256;
  return i;
}

void test_the_answer_and_the_update_are_read(void)
{
  TbFwInfo i;
  TEST_ASSERT_TRUE(tbParseFwInfo("{\"shared\":{\"fw_title\":\"IncuNest_HW19\",\"fw_version\":\"DC-0.2.0\","
                                 "\"fw_size\":1500000,\"fw_checksum\":\"ABC\",\"fw_checksum_algorithm\":\"SHA256\"}}",
                                 &i));
  TEST_ASSERT_TRUE(i.present);
  TEST_ASSERT_EQUAL_STRING("IncuNest_HW19", i.title);
  TEST_ASSERT_EQUAL_STRING("DC-0.2.0", i.version);
  TEST_ASSERT_EQUAL_UINT32(1500000, i.size);
  TEST_ASSERT_EQUAL_STRING("ABC", i.checksum);
  TEST_ASSERT_EQUAL(TbFwAlgo::Sha256, i.algo);

  TEST_ASSERT_TRUE(tbParseFwInfo("{\"fw_title\":\"T\",\"fw_version\":\"1\",\"fw_size\":10,"
                                 "\"fw_checksum_algorithm\":\"MD5\"}",
                                 &i));
  TEST_ASSERT_TRUE(i.present);
  TEST_ASSERT_EQUAL(TbFwAlgo::Other, i.algo);
}

void test_a_message_without_an_image(void)
{
  TbFwInfo i;
  TEST_ASSERT_TRUE(tbParseFwInfo("{\"shared\":{}}", &i));
  TEST_ASSERT_FALSE(i.present);
  TEST_ASSERT_TRUE(tbParseFwInfo("{\"mb_rcfg\":\"x\"}", &i));
  TEST_ASSERT_FALSE(i.present);
  TEST_ASSERT_FALSE(tbParseFwInfo("nope", &i));
  TEST_ASSERT_FALSE(i.present);
}

void test_what_is_downloaded(void)
{
  const uint32_t max = 3 * 1024 * 1024;
  TEST_ASSERT_EQUAL(TbFwDecision::Update,
                    tbFwDecide(info("IncuNest_HW19", "DC-0.2.0", 1000), "IncuNest_HW19", "DC-0.1.0", max, ""));
  // Another board, the running image, or no image.
  TEST_ASSERT_EQUAL(TbFwDecision::None,
                    tbFwDecide(info("IncuNest_HMI", "DC-0.2.0", 1000), "IncuNest_HW19", "DC-0.1.0", max, ""));
  TEST_ASSERT_EQUAL(TbFwDecision::Current,
                    tbFwDecide(info("IncuNest_HW19", "DC-0.1.0", 1000), "IncuNest_HW19", "DC-0.1.0", max, ""));
  TbFwInfo none = {};
  TEST_ASSERT_EQUAL(TbFwDecision::None, tbFwDecide(none, "IncuNest_HW19", "DC-0.1.0", max, ""));
}

void test_what_is_refused(void)
{
  const uint32_t max = 1000;
  TEST_ASSERT_EQUAL(TbFwDecision::BadSize,
                    tbFwDecide(info("T", "2", 1001), "T", "1", max, ""));
  TEST_ASSERT_EQUAL(TbFwDecision::BadSize, tbFwDecide(info("T", "2", 0), "T", "1", max, ""));
  TbFwInfo md5 = info("T", "2", 10);
  md5.algo     = TbFwAlgo::Other;
  TEST_ASSERT_EQUAL(TbFwDecision::BadChecksum, tbFwDecide(md5, "T", "1", max, ""));
  TbFwInfo short_sum = info("T", "2", 10);
  strcpy(short_sum.checksum, "abc");
  TEST_ASSERT_EQUAL(TbFwDecision::BadChecksum, tbFwDecide(short_sum, "T", "1", max, ""));
  // The same image that failed in this run is not downloaded again.
  TEST_ASSERT_EQUAL(TbFwDecision::Refused,
                    tbFwDecide(info("T", "2", 10), "T", "1", max,
                               "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"));
  // An image refused for its size or its digest stays refused: it is not
  // reported FAILED again on the next connection.
  TEST_ASSERT_EQUAL(TbFwDecision::Refused, tbFwDecide(info("T", "2", 1001), "T", "1", max, kSum));
  TbFwInfo md5_refused = info("T", "2", 10);
  md5_refused.algo     = TbFwAlgo::Other;
  TEST_ASSERT_EQUAL(TbFwDecision::Refused, tbFwDecide(md5_refused, "T", "1", max, kSum));
}

void test_chunks_and_topics(void)
{
  TEST_ASSERT_EQUAL_UINT32(3, tbFwChunks(1025));
  TEST_ASSERT_EQUAL_UINT32(2, tbFwChunks(1024));
  TEST_ASSERT_EQUAL_UINT32(512, tbFwChunkLength(1025, 1));
  TEST_ASSERT_EQUAL_UINT32(1, tbFwChunkLength(1025, 2));
  TEST_ASSERT_EQUAL_UINT32(0, tbFwChunkLength(1025, 3));
  char t[64];
  tbFwChunkRequestTopic(7, 42, t, sizeof(t));
  TEST_ASSERT_EQUAL_STRING("v2/fw/request/7/chunk/42", t);
  uint32_t req = 0;
  uint32_t n   = 0;
  const char ok[] = "v2/fw/response/7/chunk/42";
  TEST_ASSERT_TRUE(tbFwChunkResponse(ok, strlen(ok), &req, &n));
  TEST_ASSERT_EQUAL_UINT32(7, req);
  TEST_ASSERT_EQUAL_UINT32(42, n);
  const char bad1[] = "v2/fw/response/7/chunk/";
  const char bad2[] = "v2/fw/response/x/chunk/1";
  const char bad3[] = "v1/devices/me/rpc/request/1";
  TEST_ASSERT_FALSE(tbFwChunkResponse(bad1, strlen(bad1), &req, &n));
  TEST_ASSERT_FALSE(tbFwChunkResponse(bad2, strlen(bad2), &req, &n));
  TEST_ASSERT_FALSE(tbFwChunkResponse(bad3, strlen(bad3), &req, &n));
}

void test_the_telemetry_of_the_update(void)
{
  char out[128];
  tbFwCurrentJson("IncuNest_HW19", "DC-0.1.0", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("{\"current_fw_title\":\"IncuNest_HW19\",\"current_fw_version\":\"DC-0.1.0\"}", out);
  tbFwStateJson("DOWNLOADING", nullptr, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("{\"fw_state\":\"DOWNLOADING\"}", out);
  tbFwStateJson("FAILED", "signature", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("{\"fw_state\":\"FAILED\",\"fw_error\":\"signature\"}", out);
}

void test_the_checksum(void)
{
  uint8_t d[32];
  for (int i = 0; i < 32; i++) {
    d[i] = static_cast<uint8_t>((i % 8) * 0x22 + 0x01);
  }
  // 0x01 0x23 0x45 0x67 0x89 0xab 0xcd 0xef repeated
  TEST_ASSERT_TRUE(tbFwChecksumMatches(kSum, d));
  TEST_ASSERT_TRUE(tbFwChecksumMatches("0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF", d));
  d[31] ^= 1;
  TEST_ASSERT_FALSE(tbFwChecksumMatches(kSum, d));
  TEST_ASSERT_FALSE(tbFwChecksumMatches("01", d));
}

void test_the_first_chunk_names_the_project(void)
{
  uint8_t img[256] = {};
  img[0] = 0xE9;
  img[32] = 0x32;
  img[33] = 0x54;
  img[34] = 0xCD;
  img[35] = 0xAB;
  strcpy(reinterpret_cast<char *>(img + 80), "incunest_dc_motherboard");
  TEST_ASSERT_TRUE(tbFwImageIsProject(img, sizeof(img), "incunest_dc_motherboard"));
  TEST_ASSERT_FALSE(tbFwImageIsProject(img, sizeof(img), "incunest_dc_display_hmi"));
  TEST_ASSERT_FALSE(tbFwImageIsProject(img, 100, "incunest_dc_motherboard"));
  img[33] = 0;
  TEST_ASSERT_FALSE(tbFwImageIsProject(img, sizeof(img), "incunest_dc_motherboard"));
  img[33] = 0x54;
  img[0]  = 0;
  TEST_ASSERT_FALSE(tbFwImageIsProject(img, sizeof(img), "incunest_dc_motherboard"));
}

void test_a_download_asks_each_chunk_in_turn(void)
{
  TbFwDownload d;
  d.begin(1025, 0);
  TEST_ASSERT_EQUAL_UINT32(3, d.chunks());
  TEST_ASSERT_TRUE(d.askDue(0));
  d.asked(0);
  TEST_ASSERT_FALSE(d.askDue(100));
  TEST_ASSERT_FALSE(d.received(1, 512)); // not the one awaited
  TEST_ASSERT_FALSE(d.received(0, 100)); // wrong length
  TEST_ASSERT_TRUE(d.received(0, 512));
  TEST_ASSERT_TRUE(d.askDue(200));
  d.asked(200);
  TEST_ASSERT_TRUE(d.received(1, 512));
  d.asked(300);
  TEST_ASSERT_TRUE(d.received(2, 1));
  TEST_ASSERT_TRUE(d.complete());
  TEST_ASSERT_FALSE(d.askDue(400));
}

void test_a_chunk_that_never_comes_gives_up_after_the_retries(void)
{
  TbFwDownload d;
  d.begin(10, 0);
  uint32_t now = 0;
  unsigned asks = 0;
  while (d.askDue(now)) {
    d.asked(now);
    asks++;
    now += kTbFwChunkTimeoutMs;
  }
  TEST_ASSERT_EQUAL_UINT(kTbFwChunkRetries, asks);
  TEST_ASSERT_TRUE(d.gaveUp());
  TEST_ASSERT_FALSE(d.active());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_answer_and_the_update_are_read);
  RUN_TEST(test_a_message_without_an_image);
  RUN_TEST(test_what_is_downloaded);
  RUN_TEST(test_what_is_refused);
  RUN_TEST(test_chunks_and_topics);
  RUN_TEST(test_the_telemetry_of_the_update);
  RUN_TEST(test_the_checksum);
  RUN_TEST(test_the_first_chunk_names_the_project);
  RUN_TEST(test_a_download_asks_each_chunk_in_turn);
  RUN_TEST(test_a_chunk_that_never_comes_gives_up_after_the_retries);
  return UNITY_END();
}
