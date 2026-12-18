#include "tb_ota.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

const char *skipSpace(const char *p)
{
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
    ++p;
  }
  return p;
}

const char *valueOf(const char *json, const char *key)
{
  char pattern[32];
  const int n = snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(pattern)) {
    return nullptr;
  }
  const char *p = strstr(json, pattern);
  if (p == nullptr) {
    return nullptr;
  }
  p = skipSpace(p + n);
  return (*p == ':') ? skipSpace(p + 1) : nullptr;
}

// A JSON string without escapes (titles, versions and digests have none).
bool readString(const char *p, char *out, size_t len)
{
  if (p == nullptr || *p != '"' || len == 0) {
    return false;
  }
  ++p;
  size_t n = 0;
  while (*p != '"') {
    if (*p == '\0' || *p == '\\' || static_cast<unsigned char>(*p) < 0x20 || n + 1 >= len) {
      return false;
    }
    out[n++] = *p++;
  }
  out[n] = '\0';
  return true;
}

bool readU32(const char *p, uint32_t *out)
{
  if (p == nullptr || *p < '0' || *p > '9') {
    return false;
  }
  char *end         = nullptr;
  unsigned long v   = strtoul(p, &end, 10);
  if (end == p || v > 0xFFFFFFFFul || *end == '.') {
    return false;
  }
  *out = static_cast<uint32_t>(v);
  return true;
}

bool readDecimal(const char **p, char stop, uint32_t *out)
{
  const char *s = *p;
  uint32_t v    = 0;
  size_t digits = 0;
  while (*s >= '0' && *s <= '9') {
    if (digits >= 9) {
      return false;
    }
    v = v * 10 + static_cast<uint32_t>(*s - '0');
    ++s;
    ++digits;
  }
  if (digits == 0 || *s != stop) {
    return false;
  }
  *out = v;
  *p   = s;
  return true;
}

int hexValue(char c)
{
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

bool isHex64(const char *s)
{
  if (strlen(s) != 64) {
    return false;
  }
  for (size_t i = 0; i < 64; i++) {
    if (hexValue(s[i]) < 0) {
      return false;
    }
  }
  return true;
}

// Equal, case ignored (hex digests may come in either case).
bool sameText(const char *a, const char *b)
{
  while (*a != '\0' && *b != '\0') {
    if (tolower(static_cast<unsigned char>(*a)) != tolower(static_cast<unsigned char>(*b))) {
      return false;
    }
    ++a;
    ++b;
  }
  return *a == *b;
}

} // namespace

bool tbParseFwInfo(const char *json, TbFwInfo *info)
{
  if (info == nullptr) {
    return false;
  }
  memset(info, 0, sizeof(*info));
  if (json == nullptr || *skipSpace(json) != '{') {
    return false;
  }
  const char *body = json;
  const char *shared = valueOf(json, "shared");
  if (shared != nullptr && *shared == '{') {
    body = shared;
  }
  if (!readString(valueOf(body, "fw_title"), info->title, sizeof(info->title))) {
    return true; // no image named in this message
  }
  info->present = true;
  readString(valueOf(body, "fw_version"), info->version, sizeof(info->version));
  readU32(valueOf(body, "fw_size"), &info->size);
  readString(valueOf(body, "fw_checksum"), info->checksum, sizeof(info->checksum));
  char algo[16] = {};
  if (readString(valueOf(body, "fw_checksum_algorithm"), algo, sizeof(algo))) {
    info->algo = (strcmp(algo, "SHA256") == 0) ? TbFwAlgo::Sha256 : TbFwAlgo::Other;
  }
  return true;
}

TbFwDecision tbFwDecide(const TbFwInfo &info, const char *our_title, const char *our_version,
                        uint32_t max_size, const char *refused_checksum)
{
  if (!info.present || our_title == nullptr || strcmp(info.title, our_title) != 0) {
    return TbFwDecision::None;
  }
  if (our_version != nullptr && strcmp(info.version, our_version) == 0) {
    return TbFwDecision::Current;
  }
  // Before the checks of size and digest: an image refused for either is not
  // reported FAILED again on every connection.
  if (refused_checksum != nullptr && refused_checksum[0] != '\0' &&
      sameText(refused_checksum, info.checksum)) {
    return TbFwDecision::Refused;
  }
  if (info.size == 0 || info.size > max_size) {
    return TbFwDecision::BadSize;
  }
  if (info.algo != TbFwAlgo::Sha256 || !isHex64(info.checksum)) {
    return TbFwDecision::BadChecksum;
  }
  return TbFwDecision::Update;
}

const char *tbFwDecisionName(TbFwDecision d)
{
  switch (d) {
  case TbFwDecision::None:
    return "none";
  case TbFwDecision::Current:
    return "current";
  case TbFwDecision::Update:
    return "update";
  case TbFwDecision::BadSize:
    return "bad size";
  case TbFwDecision::BadChecksum:
    return "checksum not SHA-256";
  case TbFwDecision::Refused:
    return "already refused";
  }
  return "?";
}

uint32_t tbFwChunks(uint32_t size)
{
  return (size + kTbFwChunkSize - 1) / kTbFwChunkSize;
}

uint32_t tbFwChunkLength(uint32_t size, uint32_t n)
{
  const uint32_t chunks = tbFwChunks(size);
  if (n >= chunks) {
    return 0;
  }
  return (n + 1 < chunks) ? kTbFwChunkSize : size - n * kTbFwChunkSize;
}

size_t tbFwChunkRequestTopic(uint32_t req, uint32_t n, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return 0;
  }
  const int w = snprintf(out, len, "v2/fw/request/%lu/chunk/%lu", static_cast<unsigned long>(req),
                         static_cast<unsigned long>(n));
  return (w > 0 && static_cast<size_t>(w) < len) ? static_cast<size_t>(w) : 0;
}

bool tbFwChunkResponse(const char *topic, size_t topic_len, uint32_t *req, uint32_t *n)
{
  char buf[64];
  const size_t prefix = sizeof(kTbFwResponsePrefix) - 1;
  if (topic == nullptr || req == nullptr || n == nullptr || topic_len <= prefix ||
      topic_len >= sizeof(buf) || memcmp(topic, kTbFwResponsePrefix, prefix) != 0) {
    return false;
  }
  memcpy(buf, topic, topic_len);
  buf[topic_len] = '\0';
  const char *p  = buf + prefix;
  if (!readDecimal(&p, '/', req) || strncmp(p, "/chunk/", 7) != 0) {
    return false;
  }
  p += 7;
  return readDecimal(&p, '\0', n);
}

size_t tbFwCurrentJson(const char *title, const char *version, char *out, size_t len)
{
  if (title == nullptr || version == nullptr || out == nullptr || len == 0) {
    return 0;
  }
  const int w =
      snprintf(out, len, "{\"current_fw_title\":\"%s\",\"current_fw_version\":\"%s\"}", title, version);
  return (w > 0 && static_cast<size_t>(w) < len) ? static_cast<size_t>(w) : 0;
}

size_t tbFwStateJson(const char *state, const char *error, char *out, size_t len)
{
  if (state == nullptr || out == nullptr || len == 0) {
    return 0;
  }
  const int w = (error != nullptr && error[0] != '\0')
                    ? snprintf(out, len, "{\"fw_state\":\"%s\",\"fw_error\":\"%s\"}", state, error)
                    : snprintf(out, len, "{\"fw_state\":\"%s\"}", state);
  return (w > 0 && static_cast<size_t>(w) < len) ? static_cast<size_t>(w) : 0;
}

bool tbFwChecksumMatches(const char *hex, const uint8_t digest[32])
{
  if (hex == nullptr || digest == nullptr || !isHex64(hex)) {
    return false;
  }
  for (size_t i = 0; i < 32; i++) {
    const int v = hexValue(hex[2 * i]) * 16 + hexValue(hex[2 * i + 1]);
    if (v != digest[i]) {
      return false;
    }
  }
  return true;
}

bool tbFwImageIsProject(const uint8_t *first, size_t len, const char *project)
{
  const size_t name = kTbFwAppDescOffset + kTbFwProjectNameOffset;
  if (first == nullptr || project == nullptr || len < name + 32 || first[0] != 0xE9) {
    return false;
  }
  // ESP_APP_DESC_MAGIC_WORD, little endian.
  const uint8_t *d = first + kTbFwAppDescOffset;
  if (!(d[0] == 0x32 && d[1] == 0x54 && d[2] == 0xCD && d[3] == 0xAB)) {
    return false;
  }
  return strncmp(reinterpret_cast<const char *>(first + name), project, 32) == 0;
}

void TbFwDownload::begin(uint32_t size, uint32_t now_ms)
{
  active_   = size > 0;
  gave_up_  = false;
  waiting_  = false;
  size_     = size;
  chunks_   = tbFwChunks(size);
  next_     = 0;
  asked_ms_ = now_ms;
  tries_    = 0;
}

bool TbFwDownload::askDue(uint32_t now_ms)
{
  if (!active_ || gave_up_ || next_ >= chunks_) {
    return false;
  }
  if (!waiting_) {
    return true;
  }
  if (static_cast<uint32_t>(now_ms - asked_ms_) < kTbFwChunkTimeoutMs) {
    return false;
  }
  if (tries_ >= kTbFwChunkRetries) {
    gave_up_ = true;
    active_  = false;
    return false;
  }
  return true;
}

void TbFwDownload::asked(uint32_t now_ms)
{
  waiting_  = true;
  asked_ms_ = now_ms;
  tries_++;
}

bool TbFwDownload::received(uint32_t n, uint32_t len)
{
  if (!active_ || n != next_ || len != tbFwChunkLength(size_, n)) {
    return false;
  }
  next_++;
  waiting_ = false;
  tries_   = 0;
  return true;
}
