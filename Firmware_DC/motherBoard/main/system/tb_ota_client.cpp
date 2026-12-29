#include "system/tb_ota_client.h"
#include "system/family_state.h"

#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "psa/crypto.h"

#include "tb_ota.h"
#include "tb_telemetry.h"

namespace {

const char *TAG = "TB_OTA";

constexpr char kTitle[] = "IncuNest_HW19"; // CURRENT_FIRMWARE_TITLE of the current firmware on a V19

// The first chunk is checked against the real layout of the image.
static_assert(sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) == kTbFwAppDescOffset,
              "app descriptor offset");
static_assert(offsetof(esp_app_desc_t, project_name) == kTbFwProjectNameOffset, "project name offset");

// Attributes: the answer to the firmware request; Live: a change pushed by
// ThingsBoard (for the firmware and the family notice); Family: the answer
// to the family request (family_state.h).
enum class MsgKind : uint8_t { Attributes, Live, Family, Chunk };
struct Msg {
  MsgKind kind;
  uint32_t req;
  uint32_t n;
  uint16_t len;
  uint8_t data[kTbFwChunkSize + 1];
};
constexpr UBaseType_t kQueueLen = 3;
QueueHandle_t s_queue           = nullptr;

portMUX_TYPE s_mux   = portMUX_INITIALIZER_UNLOCKED;
TbOtaStatus s_status = {};

// Client task only.
char s_version[40]           = {};
uint32_t s_attr_req          = 0;
uint32_t s_fw_req            = 0;
bool s_ask_attributes        = false;
bool s_ask_family            = false;
uint32_t s_family_req        = 0;
volatile bool s_check_now    = false;
bool s_written               = false; // an image waits for the next start-up
char s_refused[72]           = {};    // checksum of the image that failed in this run
TbFwInfo s_info              = {};
TbFwDownload s_dl;
esp_ota_handle_t s_ota       = 0;
const esp_partition_t *s_part = nullptr;
psa_hash_operation_t s_hash  = PSA_HASH_OPERATION_INIT;
bool s_updated_reported      = false;
bool s_may_download          = true;
bool s_therapy               = false; // a therapy is ordered: nothing is downloaded or written
bool s_waits_therapy         = false; // an image assigned waits for the therapy to end
char s_msg[160];

template <typename F>
void withStatus(F f)
{
  portENTER_CRITICAL(&s_mux);
  f(s_status);
  portEXIT_CRITICAL(&s_mux);
}

void publish(esp_mqtt_client_handle_t c, const char *topic, const char *data, size_t len)
{
  if (c != nullptr && len > 0) {
    esp_mqtt_client_publish(c, topic, data, static_cast<int>(len), 0, 0);
  }
}

void reportState(esp_mqtt_client_handle_t c, const char *state, const char *error)
{
  publish(c, kTbTelemetryTopic, s_msg, tbFwStateJson(state, error, s_msg, sizeof(s_msg)));
}

void askAttributes(esp_mqtt_client_handle_t c)
{
  char topic[64];
  snprintf(topic, sizeof(topic), "v1/devices/me/attributes/request/%lu", static_cast<unsigned long>(++s_attr_req));
  publish(c, topic, kTbFwSharedKeysRequest, sizeof(kTbFwSharedKeysRequest) - 1);
}

void dropDownload()
{
  if (s_ota != 0) {
    esp_ota_abort(s_ota);
    s_ota = 0;
  }
  psa_hash_abort(&s_hash);
  s_dl.stop();
}

void fail(esp_mqtt_client_handle_t c, const char *error)
{
  ESP_LOGW(TAG, "update to %s failed: %s", s_info.version, error);
  dropDownload();
  snprintf(s_refused, sizeof(s_refused), "%s", s_info.checksum);
  withStatus([&](TbOtaStatus &s) {
    s.state = "failed";
    s.failures++;
    snprintf(s.last_error, sizeof(s.last_error), "%s", error);
  });
  reportState(c, "FAILED", error);
}

void start(esp_mqtt_client_handle_t c, uint32_t now)
{
  s_part = esp_ota_get_next_update_partition(nullptr);
  if (s_part == nullptr) {
    fail(c, "no partition");
    return;
  }
  if (psa_crypto_init() != PSA_SUCCESS) {
    fail(c, "no crypto");
    return;
  }
  s_hash = PSA_HASH_OPERATION_INIT;
  if (psa_hash_setup(&s_hash, PSA_ALG_SHA_256) != PSA_SUCCESS) {
    fail(c, "no hash");
    return;
  }
  s_fw_req++;
  s_dl.begin(s_info.size, now);
  ESP_LOGW(TAG, "downloading %s: %lu bytes in %lu chunks", s_info.version,
           static_cast<unsigned long>(s_info.size), static_cast<unsigned long>(s_dl.chunks()));
  withStatus([&](TbOtaStatus &s) {
    s.state = "downloading";
    s.downloads++;
    s.chunks = s_dl.chunks();
    s.chunk  = 0;
  });
  reportState(c, "DOWNLOADING", nullptr);
}

uint32_t partitionSize()
{
  const esp_partition_t *p = esp_ota_get_next_update_partition(nullptr);
  return (p != nullptr) ? p->size : 0;
}

// true if `version` ("DC-<version>") is the image the bootloader marked as
// invalid (rolled back from).
bool rolledBack(const char *version)
{
  const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
  esp_app_desc_t desc;
  if (bad == nullptr || esp_ota_get_partition_description(bad, &desc) != ESP_OK) {
    return false;
  }
  char v[40];
  snprintf(v, sizeof(v), "DC-%.30s", desc.version);
  return strcmp(v, version) == 0;
}

void onAttributes(esp_mqtt_client_handle_t c, const char *json, uint32_t now)
{
  TbFwInfo info;
  if (!tbParseFwInfo(json, &info) || !info.present) {
    return; // other attributes, or no image assigned
  }
  withStatus([&](TbOtaStatus &s) { snprintf(s.version, sizeof(s.version), "%s", info.version); });
  if (s_written || s_dl.active()) {
    return; // one image at a time; a written one waits for the start-up (known_issues #14)
  }
  // An image that the bootloader already rolled back (it did not reach the
  // network on its first start) is not downloaded again on every start-up
  // while it stays assigned: it is reported once and refused in this run.
  if (s_refused[0] == '\0' && rolledBack(info.version)) {
    s_info = info;
    fail(c, "rolled back");
    return;
  }
  const TbFwDecision d = tbFwDecide(info, kTitle, s_version, partitionSize(), s_refused);
  switch (d) {
  case TbFwDecision::None:
  case TbFwDecision::Refused:
    return;
  case TbFwDecision::Current:
    // ThingsBoard ends an update when the unit reports it running.
    if (!s_updated_reported) {
      s_updated_reported = true;
      reportState(c, "UPDATED", nullptr);
    }
    return;
  case TbFwDecision::BadSize:
  case TbFwDecision::BadChecksum:
    s_info = info;
    fail(c, tbFwDecisionName(d));
    return;
  case TbFwDecision::Update:
    if (s_therapy) {
      // Finding PRB-129: the flash is not erased and written, for minutes, under
      // a baby in therapy. Asked for again when the therapy ends.
      ESP_LOGW(TAG, "%s assigned: it waits for the therapy to end", info.version);
      s_waits_therapy = true;
      withStatus([](TbOtaStatus &s) { s.state = "waits_therapy"; });
      return;
    }
    if (!s_may_download) {
      ESP_LOGI(TAG, "%s assigned: it waits for the WiFi", info.version);
      withStatus([](TbOtaStatus &s) { s.state = "waits_wifi"; });
      return;
    }
    s_info = info;
    start(c, now);
    return;
  }
}

void finish(esp_mqtt_client_handle_t c)
{
  uint8_t digest[32];
  size_t n = 0;
  const bool hashed = psa_hash_finish(&s_hash, digest, sizeof(digest), &n) == PSA_SUCCESS && n == 32;
  if (!hashed || !tbFwChecksumMatches(s_info.checksum, digest)) {
    fail(c, "checksum");
    return;
  }
  reportState(c, "DOWNLOADED", nullptr);
  // esp_ota_end() checks the image, and its signature when signed apps are
  // required: an unsigned image, or one signed with another key, ends here.
  const esp_err_t end = esp_ota_end(s_ota);
  s_ota               = 0;
  if (end != ESP_OK) {
    fail(c, (end == ESP_ERR_OTA_VALIDATE_FAILED) ? "image or signature" : "write");
    return;
  }
  if (esp_ota_set_boot_partition(s_part) != ESP_OK) {
    fail(c, "boot partition");
    return;
  }
  s_dl.stop();
  s_written = true;
  reportState(c, "VERIFIED", nullptr);
  ESP_LOGW(TAG, "%s written to %s: it starts on the next start-up", s_info.version, s_part->label);
  withStatus([](TbOtaStatus &s) { s.state = "written"; });
}

void onChunk(esp_mqtt_client_handle_t c, const Msg &m)
{
  if (!s_dl.active() || m.req != s_fw_req || !s_dl.received(m.n, m.len)) {
    return; // late, repeated or of an old request
  }
  if (m.n == 0) {
    if (!tbFwImageIsProject(m.data, m.len, esp_app_get_description()->project_name)) {
      fail(c, "not this firmware");
      return;
    }
    if (esp_ota_begin(s_part, OTA_WITH_SEQUENTIAL_WRITES, &s_ota) != ESP_OK) {
      s_ota = 0;
      fail(c, "begin");
      return;
    }
  }
  if (psa_hash_update(&s_hash, m.data, m.len) != PSA_SUCCESS || esp_ota_write(s_ota, m.data, m.len) != ESP_OK) {
    fail(c, "write");
    return;
  }
  withStatus([&](TbOtaStatus &s) { s.chunk = s_dl.next(); });
  if (s_dl.complete()) {
    finish(c);
  }
}

} // namespace

bool tbOtaInit(void)
{
  snprintf(s_version, sizeof(s_version), "DC-%.30s", esp_app_get_description()->version);
  s_status.state = "idle";
  s_queue        = xQueueCreate(kQueueLen, sizeof(Msg));
  return s_queue != nullptr;
}

const char *tbOtaTitle(void) { return kTitle; }
const char *tbOtaVersion(void) { return s_version; }

bool tbOtaOnMqttData(const esp_mqtt_event_t *e)
{
  if (s_queue == nullptr || e == nullptr || e->topic == nullptr || e->topic_len <= 0) {
    return false;
  }
  static Msg m; // the MQTT task only
  const size_t tlen = static_cast<size_t>(e->topic_len);
  const size_t ap   = sizeof(kTbAttrResponsePrefix) - 1;
  const size_t at   = sizeof(kTbAttributesTopic) - 1;
  if (tbFwChunkResponse(e->topic, tlen, &m.req, &m.n)) {
    m.kind = MsgKind::Chunk;
  } else if (tbIsFamilyResponse(e->topic, tlen)) {
    m.kind = MsgKind::Family;
  } else if (tlen > ap && memcmp(e->topic, kTbAttrResponsePrefix, ap) == 0) {
    m.kind = MsgKind::Attributes;
  } else if (tlen == at && memcmp(e->topic, kTbAttributesTopic, at) == 0) {
    m.kind = MsgKind::Live;
  } else {
    return false;
  }
  const bool whole = e->current_data_offset == 0 && e->data_len == e->total_data_len && e->data_len > 0 &&
                     static_cast<size_t>(e->data_len) <= kTbFwChunkSize;
  if (whole) {
    m.len = static_cast<uint16_t>(e->data_len);
    memcpy(m.data, e->data, m.len);
    m.data[m.len] = 0; // attributes are read as text
  }
  if (!whole || xQueueSend(s_queue, &m, 0) != pdTRUE) {
    withStatus([](TbOtaStatus &s) { s.dropped++; });
  }
  return true;
}

void tbOtaConnected(esp_mqtt_client_handle_t c)
{
  // esp-mqtt does not keep subscriptions across connections.
  esp_mqtt_client_subscribe_single(c, kTbAttrResponseFilter, 0);
  esp_mqtt_client_subscribe_single(c, kTbAttributesTopic, 0);
  esp_mqtt_client_subscribe_single(c, kTbFwResponseFilter, 0);
  publish(c, kTbTelemetryTopic, s_msg, tbFwCurrentJson(kTitle, s_version, s_msg, sizeof(s_msg)));
  s_ask_attributes = true;
  s_ask_family     = true;
}

void tbOtaDisconnected(void)
{
  // As the current firmware: a download cut by the link starts again from
  // the first chunk on the next connection.
  if (s_dl.active()) {
    dropDownload();
    withStatus([](TbOtaStatus &s) { s.state = "idle"; });
  }
  s_waits_therapy = false; // the attributes are asked for again on every connection
  if (s_queue != nullptr) {
    xQueueReset(s_queue);
  }
}

void tbOtaCheckNow(void) { s_check_now = true; }

void tbOtaStep(esp_mqtt_client_handle_t c, uint32_t now_ms, bool may_download, bool therapy_ordered)
{
  s_may_download = may_download;
  s_therapy      = therapy_ordered;
  if (s_therapy && s_dl.active()) {
    // A therapy ordered half way through a download: the download is dropped,
    // not failed, and starts again from its first chunk when the therapy ends.
    ESP_LOGW(TAG, "download of %s dropped: a therapy was ordered. It waits for it to end",
             s_info.version);
    dropDownload();
    s_waits_therapy = true;
    withStatus([](TbOtaStatus &s) { s.state = "waits_therapy"; });
  }
  if (!s_therapy && s_waits_therapy) {
    s_waits_therapy  = false;
    s_ask_attributes = true; // what is assigned now, which may be another image
    withStatus([](TbOtaStatus &s) { s.state = "idle"; });
  }
  if (s_check_now) {
    s_check_now      = false;
    s_ask_attributes = true;
  }
  if (s_ask_attributes) {
    s_ask_attributes = false;
    askAttributes(c);
  }
  if (s_ask_family) {
    s_ask_family = false;
    char topic[64];
    publish(c, topic, kTbFamilyKeysRequest,
            tbFamilyRequestTopic(++s_family_req, topic, sizeof(topic)) > 0 ? sizeof(kTbFamilyKeysRequest) - 1 : 0);
  }
  static Msg m;
  while (xQueueReceive(s_queue, &m, 0) == pdTRUE) {
    const char *json = reinterpret_cast<const char *>(m.data);
    TbFamilyAttrs family;
    if (m.kind == MsgKind::Attributes) {
      onAttributes(c, json, now_ms);
    } else if (m.kind == MsgKind::Live) {
      onAttributes(c, json, now_ms);
      if (tbParseFamily(json, false, &family)) {
        familyApply(family, false);
      }
    } else if (m.kind == MsgKind::Family) {
      if (tbParseFamily(json, true, &family)) {
        familyApply(family, true);
      }
    } else {
      onChunk(c, m);
    }
  }
  if (s_dl.askDue(now_ms)) {
    char topic[64];
    const size_t n = tbFwChunkRequestTopic(s_fw_req, s_dl.next(), topic, sizeof(topic));
    char size[8];
    const int sl = snprintf(size, sizeof(size), "%lu", static_cast<unsigned long>(kTbFwChunkSize));
    if (n > 0 && esp_mqtt_client_publish(c, topic, size, sl, 0, 0) >= 0) {
      s_dl.asked(now_ms);
    }
  } else if (s_dl.gaveUp()) {
    fail(c, "chunk timeout");
    s_dl = TbFwDownload();
  }
}

TbOtaStatus tbOtaStatus(void)
{
  TbOtaStatus copy;
  portENTER_CRITICAL(&s_mux);
  copy = s_status;
  portEXIT_CRITICAL(&s_mux);
  return copy;
}
