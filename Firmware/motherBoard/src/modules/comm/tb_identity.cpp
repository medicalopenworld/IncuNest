#include "modules/comm/tb_identity.h"

#include <string.h>

// Ver tb_identity.h para la historia y las reglas.

static bool claim_live(const TbIdentity *id, uint32_t now_ms) {
  return id->claimed && now_ms - id->claim_ms < TB_IDENTITY_CLAIM_TIMEOUT_MS;
}

const char *tb_identity_token(const TbIdentity *id) {
  return id->token[0] != '\0' ? id->token : nullptr;
}

bool tb_identity_claim(TbIdentity *id, TbLink link, uint32_t now_ms) {
  if (tb_identity_token(id)) return false;
  if (claim_live(id, now_ms) && id->owner != link) return false;
  id->claimed = true;
  id->owner = link;
  id->claim_ms = now_ms;
  return true;
}

void tb_identity_release(TbIdentity *id, TbLink link) {
  if (id->owner == link) id->claimed = false;
}

bool tb_identity_in_flight(const TbIdentity *id, TbLink link, uint32_t now_ms) {
  return id->owner == link && claim_live(id, now_ms);
}

TbCommitResult tb_identity_commit(TbIdentity *id, const char *token) {
  if (!token || token[0] == '\0') return TB_COMMIT_INVALID;
  const size_t len = strnlen(token, TB_IDENTITY_TOKEN_MAX + 1);
  if (len > TB_IDENTITY_TOKEN_MAX) return TB_COMMIT_INVALID;
  if (tb_identity_token(id)) return TB_COMMIT_KEPT;
  memcpy(id->token, token, len + 1);
  id->claimed = false; // con token ya no hay nada que pedir
  return TB_COMMIT_NEW;
}
