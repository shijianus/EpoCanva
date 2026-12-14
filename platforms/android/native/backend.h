#ifndef EPOCANVA_ANDROID_BACKEND_H_
#define EPOCANVA_ANDROID_BACKEND_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Internal Android ABI v1. All text is strict UTF-8, counted in bytes without
// terminators. Handles and generations are opaque, positive and never reused.
// Runtime resources are immutable. Sessions belong to their opening thread.
enum ea_status {
  EA_OK, EA_INVALID, EA_RESOURCE, EA_CLOSED, EA_WRONG_THREAD, EA_STALE,
  EA_BUSY, EA_DENIED, EA_INTERNAL
};
enum { EA_MENU_ROWS = 8, EA_MAX_UTF8_BYTES = 4096, EA_MAX_PREEDIT_BYTES = 256 };
typedef struct {
  uint64_t id;
  size_t size_utf8_bytes;
  char text_utf8[EA_MAX_UTF8_BYTES];
} ea_text;
typedef struct {
  uint64_t generation, version;
  ea_text preedit;
  size_t row_count;
  ea_text rows[EA_MENU_ROWS];
} ea_menu;

// Resource buffers are borrowed only until create returns. Closing a runtime
// with live sessions returns EA_BUSY. No call throws across the ABI.
int ea_create(const char* model, size_t model_bytes, const char* expansions,
              size_t expansion_bytes, uint64_t* runtime);
int ea_release(uint64_t runtime);
// Only positively classified normal text may enter this backend.
int ea_open(uint64_t runtime, int normal, uint64_t* session, uint64_t* generation);
int ea_close(uint64_t session);
// Set the complete IME-owned preedit. Empty input queries next words. Each
// publication invalidates the previous menu, including identical input.
int ea_input(uint64_t session, uint64_t generation, const char* utf8,
             size_t size_utf8_bytes, ea_menu* out);
int ea_select(uint64_t session, uint64_t generation, uint64_t version,
              uint64_t candidate_id, ea_text* commit);
// One outstanding commit. Acceptance only affects ephemeral prediction context.
int ea_ack(uint64_t session, uint64_t generation, uint64_t commit_id, int accepted);
#ifdef __cplusplus
}
#endif
#endif
