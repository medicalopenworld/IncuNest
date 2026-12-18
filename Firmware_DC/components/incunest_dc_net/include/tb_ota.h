#pragma once
/*
 * Firmware update over ThingsBoard, pure part (E1.3 step 5).
 *
 * The protocol of ThingsBoard that the current firmware uses through its
 * Arduino SDK, written here over MQTT:
 *  - the shared attributes fw_title, fw_version, fw_size, fw_checksum and
 *    fw_checksum_algorithm say which image is assigned to the unit; they are
 *    asked for on v1/devices/me/attributes/request/<id> and come on
 *    .../attributes/response/<id>, or on v1/devices/me/attributes when they
 *    change;
 *  - the image comes in chunks: the unit asks v2/fw/request/<req>/chunk/<n>
 *    with the chunk size as the payload, and the chunk comes on
 *    v2/fw/response/<req>/chunk/<n>;
 *  - the unit reports current_fw_title / current_fw_version, and fw_state
 *    (DOWNLOADING, DOWNLOADED, VERIFIED, UPDATED, FAILED with fw_error).
 *
 * As the current firmware, the unit does not restart when the image is
 * written: it starts on the next start-up (a restart may stop a therapy). The
 * remote restart (RPC "restart") refuses while a therapy is on.
 */
#include <stddef.h>
#include <stdint.h>

inline constexpr uint32_t kTbFwChunkSize   = 512;   // FIRMWARE_PACKET_SIZE of the current firmware
inline constexpr unsigned kTbFwChunkRetries = 12;   // FIRMWARE_FAILURE_RETRIES of the current firmware
inline constexpr uint32_t kTbFwChunkTimeoutMs = 10000;
inline constexpr char kTbFwResponsePrefix[]   = "v2/fw/response/";
inline constexpr char kTbFwResponseFilter[]   = "v2/fw/response/+/chunk/+";
inline constexpr char kTbAttrResponseFilter[] = "v1/devices/me/attributes/response/+";
inline constexpr char kTbAttrResponsePrefix[] = "v1/devices/me/attributes/response/";
inline constexpr char kTbFwSharedKeysRequest[] =
    "{\"sharedKeys\":\"fw_title,fw_version,fw_size,fw_checksum,fw_checksum_algorithm\"}";

enum class TbFwAlgo : uint8_t { None, Sha256, Other };

// The image assigned to the unit, as the shared attributes say.
struct TbFwInfo {
  bool present; // fw_title came: an image is assigned
  char title[40];
  char version[40];
  uint32_t size;
  char checksum[72]; // hex
  TbFwAlgo algo;
};

// Reads the fw_* keys of an attributes message: an answer {"shared":{...}}
// or an update {...}. false if the JSON is not an object. A message without
// fw_title leaves info->present false (no image, or an update of other keys).
bool tbParseFwInfo(const char *json, TbFwInfo *info);

enum class TbFwDecision : uint8_t {
  None,          // no image assigned, or another title (another board)
  Current,       // the image is the running one
  Update,        // a new image to download
  BadSize,       // 0, or more than the partition takes
  BadChecksum,   // not SHA-256 (the only one checked), or a malformed digest
  Refused,       // the same image already failed in this run
};

TbFwDecision tbFwDecide(const TbFwInfo &info, const char *our_title, const char *our_version,
                        uint32_t max_size, const char *refused_checksum);

const char *tbFwDecisionName(TbFwDecision d);

// Number of chunks of an image, and the size of chunk n.
uint32_t tbFwChunks(uint32_t size);
uint32_t tbFwChunkLength(uint32_t size, uint32_t n);

// Topic to ask chunk n of request req: v2/fw/request/<req>/chunk/<n>.
size_t tbFwChunkRequestTopic(uint32_t req, uint32_t n, char *out, size_t len);

// Reads req and n from v2/fw/response/<req>/chunk/<n>. topic need not end in '\0'.
bool tbFwChunkResponse(const char *topic, size_t topic_len, uint32_t *req, uint32_t *n);

// Telemetry: {"current_fw_title":"...","current_fw_version":"..."} and
// {"fw_state":"..."} or {"fw_state":"FAILED","fw_error":"..."}.
size_t tbFwCurrentJson(const char *title, const char *version, char *out, size_t len);
size_t tbFwStateJson(const char *state, const char *error, char *out, size_t len);

// The hex digest from ThingsBoard against the computed one (case ignored).
bool tbFwChecksumMatches(const char *hex, const uint8_t digest[32]);

// The first chunk of an image: an ESP32 app image (magic 0xE9) whose app
// descriptor names `project`. Lets the unit drop an image of another
// firmware (the current one, the display...) at the first chunk instead of
// after the whole download.
inline constexpr size_t kTbFwAppDescOffset     = 32; // image header + first segment header
inline constexpr size_t kTbFwProjectNameOffset = 48; // in esp_app_desc_t
bool tbFwImageIsProject(const uint8_t *first, size_t len, const char *project);

// Download of one image: which chunk to ask for and when, and when to give up.
class TbFwDownload {
public:
  void begin(uint32_t size, uint32_t now_ms);
  bool active() const { return active_; }
  uint32_t next() const { return next_; }
  uint32_t chunks() const { return chunks_; }
  // true when chunk next() must be (re)asked now: just begun, just received
  // the previous one, or the last ask timed out. false once it gave up.
  bool askDue(uint32_t now_ms);
  void asked(uint32_t now_ms);
  // A chunk came: true if it is the one awaited with the right length (then
  // the caller writes it and the next one is due); a wrong one is ignored.
  bool received(uint32_t n, uint32_t len);
  bool complete() const { return active_ && next_ == chunks_; }
  bool gaveUp() const { return gave_up_; }
  void stop() { active_ = false; }

private:
  bool active_      = false;
  bool gave_up_     = false;
  bool waiting_     = false;
  uint32_t size_    = 0;
  uint32_t chunks_  = 0;
  uint32_t next_    = 0;
  uint32_t asked_ms_ = 0;
  unsigned tries_   = 0;
};
