/*
 * Activation of the unit's Onomondo SIM for the hardware test (E1.4): the
 * key and the HTTPS requests. What to ask and what each answer means is in
 * sim_activation (incunest_dc_net, pure and tested on a PC).
 */
#pragma once

#include <stddef.h>

// The key, DC_ONOMONDO_API_KEY of the local Credentials.h compiled into the
// image, as in the current firmware (DIF-177). false when the image has none
// (the CI's) or it does not look like a key. The caller wipes it. Never
// logged.
bool simKeyRead(char *out, size_t len);

// One request to the Onomondo API over the default route, certificate
// checked with the bundle. *status is 0 when no HTTP status line came back.
// body: the JSON to send, or nullptr. The answer goes into resp (cut to len).
void simApiRequest(const char *method, const char *iccid, const char *key, const char *body,
                   int *status, char *resp, size_t len);

// Wipes a buffer that held the key, so the compiler cannot drop it.
void simWipe(void *p, size_t len);
