#ifndef MEHTA_FRONTEND_ABI_H
#define MEHTA_FRONTEND_ABI_H

#include "types.h"

#define ABI_VERSION       "1.3"
#define ABI_MAX_RESP      3072
#define ABI_MAX_EVENTS    16
#define ABI_EVENT_MAX_LEN 128

typedef struct abi_context {
    uint32_t (*get_uptime_ms)(void);
    uint32_t (*get_ticks)(void);
} abi_context_t;

/* Initializes the ABI and registers ctx->get_uptime_ms as the optional VFS and AI clock. */
void abi_init(const abi_context_t *ctx);
void abi_emit_event(const char *kind, const char *detail);
int  abi_handle_command(const char *cmd_line, char *resp_buf, size_t resp_cap);

#endif
