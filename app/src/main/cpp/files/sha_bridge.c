// Built with the vendored liblzma target so its private check state and
// configuration never cross the C++ ABI.
#include "check.h"
#include "sha_bridge.h"

void *wl_hash_new(void) {
    lzma_check_state *s = malloc(sizeof(*s));
    if (s) lzma_check_init(s, LZMA_CHECK_SHA256);
    return s;
}
void wl_hash_update(void *s, const void *data, size_t n) {
    lzma_check_update(s, LZMA_CHECK_SHA256, data, n);
}
void wl_hash_finish(void *s, void *out) {
    lzma_check_state *state = s;
    lzma_check_finish(state, LZMA_CHECK_SHA256);
    memcpy(out, state->buffer.u8, 32);
}
