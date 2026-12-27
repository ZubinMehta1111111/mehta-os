#include "frontend_abi.h"
#include "ai.h"
#include "kstring.h"
#include "mm.h"
#include "proc.h"
#include "vfs.h"
#include <stdarg.h>

static abi_context_t g_ctx = { NULL, NULL };

typedef struct abi_event {
    uint32_t seq;
    uint32_t ts_ms;
    char     kind[24];
    char     detail[ABI_EVENT_MAX_LEN];
} abi_event_t;

static abi_event_t g_events[ABI_MAX_EVENTS];
static uint32_t    g_event_seq = 0;
static size_t      g_event_count = 0;

/* Static scratch buffers to keep all stack frames < 1024 B on the 16 KiB kernel stack */
static char        g_cat_raw[VFS_DATA_MAX];
static char        g_cat_esc[VFS_DATA_MAX * 2 + 1];
static char        g_write_unesc[VFS_DATA_MAX];
static vfs_stat_t  g_ls_items[VFS_MAX_NODES];
static proc_info_t g_ps_list[PROC_MAX_TASKS];

static uint32_t now_ms(void) {
    return g_ctx.get_uptime_ms ? g_ctx.get_uptime_ms() : 0;
}

static uint32_t now_ticks(void) {
    return g_ctx.get_ticks ? g_ctx.get_ticks() : 0;
}

void abi_init(const abi_context_t *ctx) {
    if (ctx) {
        g_ctx = *ctx;
    } else {
        g_ctx.get_uptime_ms = NULL;
        g_ctx.get_ticks = NULL;
    }
    vfs_set_clock(g_ctx.get_uptime_ms);
    ai_set_clock(g_ctx.get_uptime_ms);
    kmemset(g_events, 0, sizeof(g_events));
    g_event_seq = 0;
    g_event_count = 0;
    abi_emit_event("boot", "Mehta OS backend online");
}

void abi_emit_event(const char *kind, const char *detail) {
    size_t idx = g_event_seq % ABI_MAX_EVENTS;
    g_event_seq++;
    g_events[idx].seq = g_event_seq;
    g_events[idx].ts_ms = now_ms();
    kstrncpy(g_events[idx].kind, kind ? kind : "info", sizeof(g_events[idx].kind) - 1);
    g_events[idx].kind[sizeof(g_events[idx].kind) - 1] = '\0';
    kstrncpy(g_events[idx].detail, detail ? detail : "", sizeof(g_events[idx].detail) - 1);
    g_events[idx].detail[sizeof(g_events[idx].detail) - 1] = '\0';
    if (g_event_count < ABI_MAX_EVENTS) g_event_count++;
}

static void json_escape(const char *src, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    size_t j = 0;
    for (size_t i = 0; src && src[i] && j + 2 < cap; i++) {
        char c = src[i];
        if (c == '"' || c == '\\') {
            dst[j++] = '\\';
            dst[j++] = c;
        } else if (c == '\n') {
            dst[j++] = '\\';
            dst[j++] = 'n';
        } else if (c == '\r') {
            dst[j++] = '\\';
            dst[j++] = 'r';
        } else if (c == '\t') {
            dst[j++] = '\\';
            dst[j++] = 't';
        } else if (c >= 32 && c <= 126) {
            dst[j++] = c;
        }
    }
    dst[j] = '\0';
}

/*
 * Safe bounded append into resp_buf.
 * Reserves `reserve_tail` bytes (plus NUL) so closing "]}" always fits and `off`
 * can never exceed `cap` or cause `cap - off` underflow.
 * Returns true if the entire formatted chunk fit; false (and rolls back) if truncated.
 */
static bool abi_append(char *buf, size_t cap, size_t *off, size_t reserve_tail, const char *fmt, ...) {
    if (!buf || !off || cap == 0 || *off >= cap) return false;
    if (reserve_tail + 1 >= cap || *off >= cap - reserve_tail - 1) return false;

    size_t avail = cap - *off - reserve_tail;
    va_list ap;
    va_start(ap, fmt);
    int written = kvsnprintf(buf + *off, avail, fmt, ap);
    va_end(ap);

    if (written < 0 || (size_t)written >= avail) {
        buf[*off] = '\0';
        return false;
    }
    *off += (size_t)written;
    return true;
}

static int fmt_err(char *buf, size_t cap, const char *cmd, const char *code, const char *msg) {
    char esc_cmd[80];
    char esc_msg[192];
    json_escape(cmd ? cmd : "", esc_cmd, sizeof(esc_cmd));
    json_escape(msg ? msg : "", esc_msg, sizeof(esc_msg));
    return ksnprintf(buf, cap,
                     "{\"ok\":false,\"abi\":\"%s\",\"cmd\":\"%s\",\"error\":{\"code\":\"%s\",\"message\":\"%s\"}}",
                     ABI_VERSION, esc_cmd, code ? code : "EINVAL", esc_msg);
}

static const char *skip_spaces(const char *s) {
    while (s && (*s == ' ' || *s == '\t')) s++;
    return s;
}

static size_t next_token(const char **p, char *out, size_t cap, bool *truncated) {
    const char *s = skip_spaces(*p);
    size_t n = 0;
    while (*s && *s != ' ' && *s != '\t') {
        if (cap > 0 && n + 1 < cap) out[n] = *s;
        n++;
        s++;
    }
    if (cap > 0) out[(n < cap) ? n : (cap - 1)] = '\0';
    if (truncated) *truncated = (cap > 0 && n >= cap);
    *p = s;
    return n;
}

static bool parse_u32(const char *s, uint32_t *out) {
    if (!s || s[0] == '\0' || !out) return false;
    uint32_t val = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        uint32_t d = (uint32_t)(s[i] - '0');
        if (val > (0xFFFFFFFFu - d) / 10u) return false;
        val = val * 10u + d;
    }
    *out = val;
    return true;
}

/* Returns 0 on OK, -1 on EINVAL (invalid escape/char), -2 on EFBIG */
static int unescape_write_payload(const char *src, char *dst, size_t dst_cap, size_t *out_len) {
    size_t j = 0;
    for (size_t i = 0; src && src[i] != '\0'; i++) {
        char c = src[i];
        char out_c = c;
        if (c == '\\') {
            if (src[i + 1] == '\0') return -1;
            char nxt = src[i + 1];
            if (nxt == 'n')        out_c = '\n';
            else if (nxt == 'r')   out_c = '\r';
            else if (nxt == 't')   out_c = '\t';
            else if (nxt == '\\') out_c = '\\';
            else if (nxt == '"')   out_c = '"';
            else return -1;
            i++;
        } else if ((uint8_t)c < 32 && c != '\n' && c != '\r' && c != '\t') {
            return -1;
        } else if ((uint8_t)c > 126) {
            return -1;
        }
        if (j + 1 >= dst_cap) return -2;
        dst[j++] = out_c;
    }
    dst[j] = '\0';
    if (out_len) *out_len = j;
    return 0;
}

static int handle_sync(const char *args, char *resp_buf, size_t resp_cap) {
    if (*skip_spaces(args) != '\0') {
        return fmt_err(resp_buf, resp_cap, "sync", "EINVAL", "unexpected trailing arguments");
    }

    vfs_sync_result_t res;
    /* Keep the full snapshot consistent with respect to other kernel threads. */
    proc_preempt_disable();
    vfs_err_t err = vfs_sync(now_ms(), &res);
    const char *backend = vfs_backend_name();
    proc_preempt_enable();

    if (err != VFS_OK) {
        return fmt_err(resp_buf, resp_cap, "sync", vfs_strerror(err), "disk sync failed");
    }
    abi_emit_event("vfs.sync", backend);
    return ksnprintf(resp_buf, resp_cap,
                     "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"sync\",\"data\":{"
                     "\"backend\":\"%s\",\"flushed\":%s,\"generation\":%u,"
                     "\"sectors_written\":%u,\"sync_ms\":%u}}",
                     ABI_VERSION, backend, res.flushed ? "true" : "false",
                     res.generation, res.sectors_written, res.sync_ms);
}

static int ai_response(char *buf, size_t cap, int written) {
    if (written < 0 || (size_t)written >= cap)
        return fmt_err(buf, cap, "ai", "ENOMEM", "response buffer too small");
    return written;
}

static int handle_ai(const char *args, char *resp_buf, size_t resp_cap) {
    const char *p = args;
    char sub[16];
    bool trunc = false;
    if (next_token(&p, sub, sizeof(sub), &trunc) == 0 || trunc)
        return fmt_err(resp_buf, resp_cap, "ai", "EINVAL", "expected ai subcommand: status, models, run, or bench");

    static ai_stats_t st;
    static ai_result_t res;
    static ai_bench_result_t bench;
    static char output[256];

    if (kstrcmp(sub, "run") == 0) {
        char model[32];
        if (next_token(&p, model, sizeof(model), &trunc) == 0)
            return fmt_err(resp_buf, resp_cap, "ai", "EINVAL", "model name required");
        if (trunc)
            return fmt_err(resp_buf, resp_cap, "ai", "ENOENT", "unknown model");
        const char *input = skip_spaces(p);
        if (!*input) {
            /* Unknown models are reported as ENOENT even when input is absent. */
            bool known = false;
            for (uint32_t i = 0; i < AI_MODEL_COUNT; i++) {
                const ai_model_t *m = ai_get_model(i);
                if (m && kstrcmp(m->name, model) == 0) known = true;
            }
            ai_get_stats(&st);
            if (st.ready && !known)
                return fmt_err(resp_buf, resp_cap, "ai", "ENOENT", "unknown model");
            return fmt_err(resp_buf, resp_cap, "ai", "EINVAL", "model input required");
        }

        proc_preempt_disable();
        ai_err_t e = ai_run(model, input, &res);
        if (e != AI_OK) {
            proc_preempt_enable();
            const char *msg = e == AI_ENOENT ? "unknown model" :
                              e == AI_ENOMEM ? "tensor arena exhausted" :
                              e == AI_ENOTREADY ? "ai engine not initialized" :
                              "invalid model input";
            return fmt_err(resp_buf, resp_cap, "ai", ai_strerror(e), msg);
        }

        char esc_model[64];
        char esc_text[64];
        json_escape(res.model, esc_model, sizeof(esc_model));
        if (res.id == AI_MODEL_XOR) {
            ksnprintf(output, sizeof(output), "%d", res.values[0]);
        } else if (res.id == AI_MODEL_LINEAR) {
            json_escape(res.label, esc_text, sizeof(esc_text));
            ksnprintf(output, sizeof(output),
                      "{\"label\":\"%s\",\"index\":%u,\"scores\":[%d,%d,%d]}",
                      esc_text, res.class_index, res.values[0], res.values[1], res.values[2]);
        } else {
            json_escape(res.text, esc_text, sizeof(esc_text));
            ksnprintf(output, sizeof(output), "\"%s\"", esc_text);
        }
        abi_emit_event("ai.job", res.model);
        int n = ksnprintf(resp_buf, resp_cap,
                          "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"ai\",\"data\":{"
                          "\"model\":\"%s\",\"output\":%s,\"latency_ms\":%u,\"macs\":%u,\"job_id\":%u}}",
                          ABI_VERSION, esc_model, output, res.latency_ms, res.macs, res.job_id);
        proc_preempt_enable();
        return ai_response(resp_buf, resp_cap, n);
    }

    if (kstrcmp(sub, "status") != 0 && kstrcmp(sub, "models") != 0 &&
        kstrcmp(sub, "bench") != 0)
        return fmt_err(resp_buf, resp_cap, "ai", "EINVAL", "unknown ai subcommand");
    if (*skip_spaces(p) != '\0')
        return fmt_err(resp_buf, resp_cap, "ai", "EINVAL", "unexpected trailing arguments");

    if (kstrcmp(sub, "status") == 0) {
        ai_get_stats(&st);
        int n = ksnprintf(resp_buf, resp_cap,
                          "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"ai\",\"data\":{"
                          "\"ready\":%s,\"arena_used\":%u,\"arena_total\":%u,"
                          "\"models_loaded\":%u,\"jobs_completed\":%u,\"last_job_ms\":%u,\"total_macs\":%u}}",
                          ABI_VERSION, st.ready ? "true" : "false",
                          st.arena_bytes_used, st.arena_bytes_total, st.models_loaded,
                          st.jobs_completed, st.last_job_ms, st.total_macs);
        return ai_response(resp_buf, resp_cap, n);
    }

    if (kstrcmp(sub, "models") == 0) {
        size_t off = 0;
        bool ok = abi_append(resp_buf, resp_cap, &off, 2,
                             "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"ai\",\"data\":[", ABI_VERSION);
        for (uint32_t i = 0; ok && i < AI_MODEL_COUNT; i++) {
            const ai_model_t *m = ai_get_model(i);
            if (!m) break;
            static char name[64], kind[32], path[VFS_PATH_MAX * 2 + 1];
            json_escape(m->name, name, sizeof(name));
            json_escape(m->kind, kind, sizeof(kind));
            json_escape(m->path, path, sizeof(path));
            ok = abi_append(resp_buf, resp_cap, &off, 2,
                            "%s{\"name\":\"%s\",\"kind\":\"%s\",\"params\":%u,"
                            "\"input_dim\":%u,\"output_dim\":%u,\"path\":\"%s\"}",
                            i ? "," : "", name, kind, m->params,
                            m->input_dim, m->output_dim, path);
        }
        if (!ok) return fmt_err(resp_buf, resp_cap, "ai", "ENOMEM", "response buffer too small");
        resp_buf[off++] = ']';
        resp_buf[off++] = '}';
        resp_buf[off] = '\0';
        return (int)off;
    }

    ai_err_t e = ai_bench(&bench);
    if (e != AI_OK)
        return fmt_err(resp_buf, resp_cap, "ai", ai_strerror(e), "ai benchmark failed");
    int n = ksnprintf(resp_buf, resp_cap,
                      "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"ai\",\"data\":{"
                      "\"dim\":%u,\"macs\":%u,\"latency_ms\":%u,\"kmacs_per_sec\":%u}}",
                      ABI_VERSION, bench.dim, bench.macs, bench.latency_ms, bench.kmacs_per_sec);
    return ai_response(resp_buf, resp_cap, n);
}

int abi_handle_command(const char *cmd_line, char *resp_buf, size_t resp_cap) {
    if (!resp_buf || resp_cap < 64) return -1;
    if (!cmd_line) return fmt_err(resp_buf, resp_cap, "", "EINVAL", "null command");

    const char *p = cmd_line;
    char cmd[32];
    bool trunc = false;
    if (next_token(&p, cmd, sizeof(cmd), &trunc) == 0) {
        return fmt_err(resp_buf, resp_cap, "", "EINVAL", "empty abi command");
    }
    if (trunc) {
        return fmt_err(resp_buf, resp_cap, cmd, "EINVAL", "command name too long");
    }

    if (kstrcmp(cmd, "ping") == 0) {
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"ping\",\"data\":{\"pong\":true,\"uptime_ms\":%u}}",
                         ABI_VERSION, now_ms());
    }

    if (kstrcmp(cmd, "status") == 0) {
        mem_stats_t ms;
        vfs_stats_t vs;
        ai_stats_t as;
        char esc_backend[64];
        mm_get_stats(&ms);
        vfs_get_stats(&vs);
        ai_get_stats(&as);
        json_escape(vs.backend ? vs.backend : "ramfs", esc_backend, sizeof(esc_backend));
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"status\",\"data\":{"
                         "\"os\":\"%s\",\"version\":\"%s\",\"arch\":\"%s\","
                         "\"uptime_ms\":%u,\"ticks\":%u,\"procs\":%u,\"vfs_nodes\":%u,"
                         "\"heap_used\":%u,\"heap_free\":%u,\"heap_total\":%u,"
                         "\"capabilities\":[\"spawn\",\"kill\",\"write_unescape\",\"cat_1024\",\"storage\",\"sync\",\"ai\"],"
                         "\"storage\":{\"backend\":\"%s\",\"persistent\":%s,\"dirty\":%s},\"ai\":{\"models_loaded\":%u,\"jobs_completed\":%u,\"arena_used\":%u,\"arena_total\":%u}}}",
                         ABI_VERSION, MEHTA_OS_NAME, MEHTA_OS_VERSION, MEHTA_OS_ARCH,
                         now_ms(), now_ticks(), (uint32_t)proc_count(), (uint32_t)vfs_node_count(),
                         (uint32_t)ms.used_bytes, (uint32_t)ms.free_bytes, (uint32_t)ms.total_bytes,
                         esc_backend, vs.persistent ? "true" : "false", vs.dirty ? "true" : "false",
                         as.models_loaded, as.jobs_completed, as.arena_bytes_used, as.arena_bytes_total);
    }

    if (kstrcmp(cmd, "ai") == 0) {
        return handle_ai(p, resp_buf, resp_cap);
    }

    if (kstrcmp(cmd, "sync") == 0) {
        return handle_sync(p, resp_buf, resp_cap);
    }

    if (kstrcmp(cmd, "storage") == 0) {
        vfs_stats_t vs;
        vfs_get_stats(&vs);
        char esc_backend[64];
        json_escape(vs.backend ? vs.backend : "ramfs", esc_backend, sizeof(esc_backend));
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"storage\",\"data\":{"
                         "\"backend\":\"%s\",\"persistent\":%s,\"writable\":%s,"
                         "\"nodes_used\":%u,\"nodes_max\":%u,\"bytes_used\":%u,\"max_file_bytes\":%u,"
                         "\"fs\":\"%s\",\"generation\":%u,\"dirty\":%s,\"last_sync_ms\":%u,"
                         "\"sectors_total\":%u,\"last_error\":\"%s\"}}",
                         ABI_VERSION, esc_backend,
                         vs.persistent ? "true" : "false",
                         vs.writable ? "true" : "false",
                         (uint32_t)vs.nodes_used, (uint32_t)vs.nodes_max,
                         (uint32_t)vs.bytes_used, (uint32_t)vs.max_file_bytes,
                         vs.fs, vs.generation, vs.dirty ? "true" : "false",
                         vs.last_sync_ms, vs.sectors_total, vs.last_error);
    }

    if (kstrcmp(cmd, "mem") == 0) {
        mem_stats_t ms;
        mm_get_stats(&ms);
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"mem\",\"data\":{"
                         "\"total\":%u,\"used\":%u,\"free\":%u,\"blocks\":%u,"
                         "\"active_allocs\":%u,\"total_allocs\":%u,\"total_frees\":%u,\"invalid_frees\":%u}}",
                         ABI_VERSION, (uint32_t)ms.total_bytes, (uint32_t)ms.used_bytes,
                         (uint32_t)ms.free_bytes, (uint32_t)ms.block_count,
                         (uint32_t)ms.active_allocs, (uint32_t)ms.total_allocs,
                         (uint32_t)ms.total_frees, (uint32_t)ms.invalid_frees);
    }

    if (kstrcmp(cmd, "ps") == 0) {
        size_t n = proc_list(g_ps_list, PROC_MAX_TASKS);
        size_t off = 0;
        if (!abi_append(resp_buf, resp_cap, &off, 2,
                        "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"ps\",\"data\":[",
                        ABI_VERSION)) {
            return fmt_err(resp_buf, resp_cap, "ps", "ENOMEM", "response buffer too small");
        }
        for (size_t i = 0; i < n; i++) {
            char esc_name[PROC_NAME_MAX * 2 + 1];
            json_escape(g_ps_list[i].name, esc_name, sizeof(esc_name));
            if (!abi_append(resp_buf, resp_cap, &off, 2,
                            "%s{\"pid\":%u,\"name\":\"%s\",\"state\":\"%s\",\"ticks\":%u,\"prio\":%u,\"protected\":%s}",
                            (i > 0) ? "," : "",
                            g_ps_list[i].pid, esc_name, proc_state_str(g_ps_list[i].state),
                            g_ps_list[i].ticks, g_ps_list[i].priority,
                            proc_is_protected(g_ps_list[i].pid) ? "true" : "false")) {
                break;
            }
        }
        abi_append(resp_buf, resp_cap, &off, 0, "]}");
        return (int)off;
    }

    if (kstrcmp(cmd, "spawn") == 0) {
        char name[PROC_NAME_MAX];
        if (next_token(&p, name, sizeof(name), &trunc) == 0) {
            return fmt_err(resp_buf, resp_cap, "spawn", "EINVAL", "process name required");
        }
        if (trunc) {
            return fmt_err(resp_buf, resp_cap, "spawn", "EINVAL", "process name too long");
        }
        for (size_t i = 0; name[i] != '\0'; i++) {
            if ((uint8_t)name[i] < 33 || (uint8_t)name[i] > 126 || name[i] == '"' || name[i] == '\\') {
                return fmt_err(resp_buf, resp_cap, "spawn", "EINVAL", "invalid characters in process name");
            }
        }

        uint32_t prio = 2;
        char prio_str[16];
        if (next_token(&p, prio_str, sizeof(prio_str), &trunc) > 0) {
            if (trunc || !parse_u32(prio_str, &prio) || prio > 99) {
                return fmt_err(resp_buf, resp_cap, "spawn", "EINVAL", "invalid priority (expected 0..99)");
            }
            if (*skip_spaces(p) != '\0') {
                return fmt_err(resp_buf, resp_cap, "spawn", "EINVAL", "unexpected trailing arguments");
            }
        }

        int32_t pid = proc_spawn(name, PROC_READY, prio);
        if (pid < 0) {
            return fmt_err(resp_buf, resp_cap, "spawn", "ENOSPC", "process table full");
        }
        abi_emit_event("proc.spawn", name);
        char esc_name[PROC_NAME_MAX * 2 + 1];
        json_escape(name, esc_name, sizeof(esc_name));
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"spawn\",\"data\":{"
                         "\"pid\":%d,\"name\":\"%s\",\"state\":\"READY\",\"prio\":%u,\"protected\":false}}",
                         ABI_VERSION, pid, esc_name, prio);
    }

    if (kstrcmp(cmd, "kill") == 0) {
        char pid_str[16];
        if (next_token(&p, pid_str, sizeof(pid_str), &trunc) == 0) {
            return fmt_err(resp_buf, resp_cap, "kill", "EINVAL", "pid required");
        }
        uint32_t pid = 0;
        if (trunc || !parse_u32(pid_str, &pid) || pid == 0) {
            return fmt_err(resp_buf, resp_cap, "kill", "EINVAL", "invalid pid");
        }
        if (*skip_spaces(p) != '\0') {
            return fmt_err(resp_buf, resp_cap, "kill", "EINVAL", "unexpected trailing arguments");
        }
        if (proc_is_protected(pid)) {
            return fmt_err(resp_buf, resp_cap, "kill", "EPERM", "cannot kill protected system process");
        }
        if (!proc_kill(pid)) {
            return fmt_err(resp_buf, resp_cap, "kill", "ENOENT", "process not found");
        }
        abi_emit_event("proc.kill", pid_str);
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"kill\",\"data\":{\"pid\":%u}}",
                         ABI_VERSION, pid);
    }

    if (kstrcmp(cmd, "ls") == 0) {
        char path[VFS_PATH_MAX];
        if (next_token(&p, path, sizeof(path), &trunc) == 0) {
            kstrcpy(path, "/");
        } else if (trunc) {
            return fmt_err(resp_buf, resp_cap, "ls", "EINVAL", "path too long");
        }
        int n = vfs_ls(path, g_ls_items, VFS_MAX_NODES);
        if (n < 0) {
            return fmt_err(resp_buf, resp_cap, "ls", vfs_strerror((vfs_err_t)n), "ls failed");
        }
        size_t off = 0;
        if (!abi_append(resp_buf, resp_cap, &off, 2,
                        "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"ls\",\"data\":[",
                        ABI_VERSION)) {
            return fmt_err(resp_buf, resp_cap, "ls", "ENOMEM", "response buffer too small");
        }
        for (int i = 0; i < n; i++) {
            char esc_p[VFS_PATH_MAX * 2 + 1];
            json_escape(g_ls_items[i].path, esc_p, sizeof(esc_p));
            if (!abi_append(resp_buf, resp_cap, &off, 2,
                            "%s{\"path\":\"%s\",\"type\":\"%s\",\"size\":%u}",
                            (i > 0) ? "," : "",
                            esc_p,
                            g_ls_items[i].type == VFS_DIR ? "dir" : "file",
                            (uint32_t)g_ls_items[i].size)) {
                break;
            }
        }
        abi_append(resp_buf, resp_cap, &off, 0, "]}");
        return (int)off;
    }

    if (kstrcmp(cmd, "stat") == 0) {
        char path[VFS_PATH_MAX];
        if (next_token(&p, path, sizeof(path), &trunc) == 0) {
            return fmt_err(resp_buf, resp_cap, "stat", "EINVAL", "path required");
        }
        if (trunc) {
            return fmt_err(resp_buf, resp_cap, "stat", "EINVAL", "path too long");
        }
        vfs_stat_t st;
        vfs_err_t err = vfs_stat(path, &st);
        if (err != VFS_OK) {
            return fmt_err(resp_buf, resp_cap, "stat", vfs_strerror(err), "stat failed");
        }
        char esc_p[VFS_PATH_MAX * 2 + 1];
        json_escape(st.path, esc_p, sizeof(esc_p));
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"stat\",\"data\":{\"path\":\"%s\",\"type\":\"%s\",\"size\":%u}}",
                         ABI_VERSION, esc_p, st.type == VFS_DIR ? "dir" : "file", (uint32_t)st.size);
    }

    if (kstrcmp(cmd, "cat") == 0) {
        char path[VFS_PATH_MAX];
        if (next_token(&p, path, sizeof(path), &trunc) == 0) {
            return fmt_err(resp_buf, resp_cap, "cat", "EINVAL", "path required");
        }
        if (trunc) {
            return fmt_err(resp_buf, resp_cap, "cat", "EINVAL", "path too long");
        }
        size_t rlen = 0;
        vfs_err_t err = vfs_read(path, g_cat_raw, sizeof(g_cat_raw), &rlen);
        if (err != VFS_OK) {
            return fmt_err(resp_buf, resp_cap, "cat", vfs_strerror(err), "read failed");
        }
        json_escape(g_cat_raw, g_cat_esc, sizeof(g_cat_esc));
        char esc_p[VFS_PATH_MAX * 2 + 1];
        json_escape(path, esc_p, sizeof(esc_p));
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"cat\",\"data\":{\"path\":\"%s\",\"size\":%u,\"content\":\"%s\"}}",
                         ABI_VERSION, esc_p, (uint32_t)rlen, g_cat_esc);
    }

    if (kstrcmp(cmd, "write") == 0) {
        char path[VFS_PATH_MAX];
        if (next_token(&p, path, sizeof(path), &trunc) == 0) {
            return fmt_err(resp_buf, resp_cap, "write", "EINVAL", "path and content required");
        }
        if (trunc) {
            return fmt_err(resp_buf, resp_cap, "write", "EINVAL", "path too long");
        }
        const char *content = skip_spaces(p);
        size_t ulen = 0;
        int ur = unescape_write_payload(content, g_write_unesc, sizeof(g_write_unesc), &ulen);
        if (ur == -1) {
            return fmt_err(resp_buf, resp_cap, "write", "EINVAL", "invalid escape sequence or character");
        }
        if (ur == -2) {
            return fmt_err(resp_buf, resp_cap, "write", "EFBIG", "content exceeds VFS_DATA_MAX");
        }
        vfs_err_t err = vfs_write(path, g_write_unesc, ulen);
        if (err != VFS_OK) {
            return fmt_err(resp_buf, resp_cap, "write", vfs_strerror(err), "write failed");
        }
        abi_emit_event("vfs.write", path);
        char esc_p[VFS_PATH_MAX * 2 + 1];
        json_escape(path, esc_p, sizeof(esc_p));
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"write\",\"data\":{\"path\":\"%s\",\"bytes\":%u}}",
                         ABI_VERSION, esc_p, (uint32_t)ulen);
    }

    if (kstrcmp(cmd, "mkdir") == 0) {
        char path[VFS_PATH_MAX];
        if (next_token(&p, path, sizeof(path), &trunc) == 0) {
            return fmt_err(resp_buf, resp_cap, "mkdir", "EINVAL", "path required");
        }
        if (trunc) {
            return fmt_err(resp_buf, resp_cap, "mkdir", "EINVAL", "path too long");
        }
        vfs_err_t err = vfs_mkdir(path);
        if (err != VFS_OK) {
            return fmt_err(resp_buf, resp_cap, "mkdir", vfs_strerror(err), "mkdir failed");
        }
        abi_emit_event("vfs.mkdir", path);
        char esc_p[VFS_PATH_MAX * 2 + 1];
        json_escape(path, esc_p, sizeof(esc_p));
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"mkdir\",\"data\":{\"path\":\"%s\"}}",
                         ABI_VERSION, esc_p);
    }

    if (kstrcmp(cmd, "rm") == 0) {
        char path[VFS_PATH_MAX];
        if (next_token(&p, path, sizeof(path), &trunc) == 0) {
            return fmt_err(resp_buf, resp_cap, "rm", "EINVAL", "path required");
        }
        if (trunc) {
            return fmt_err(resp_buf, resp_cap, "rm", "EINVAL", "path too long");
        }
        vfs_err_t err = vfs_rm(path);
        if (err != VFS_OK) {
            return fmt_err(resp_buf, resp_cap, "rm", vfs_strerror(err), "rm failed");
        }
        abi_emit_event("vfs.rm", path);
        char esc_p[VFS_PATH_MAX * 2 + 1];
        json_escape(path, esc_p, sizeof(esc_p));
        return ksnprintf(resp_buf, resp_cap,
                         "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"rm\",\"data\":{\"path\":\"%s\"}}",
                         ABI_VERSION, esc_p);
    }

    if (kstrcmp(cmd, "events") == 0) {
        size_t off = 0;
        if (!abi_append(resp_buf, resp_cap, &off, 2,
                        "{\"ok\":true,\"abi\":\"%s\",\"cmd\":\"events\",\"data\":[",
                        ABI_VERSION)) {
            return fmt_err(resp_buf, resp_cap, "events", "ENOMEM", "response buffer too small");
        }
        size_t start = (g_event_seq > ABI_MAX_EVENTS) ? (g_event_seq - ABI_MAX_EVENTS) : 0;
        for (size_t i = 0; i < g_event_count; i++) {
            abi_event_t *ev = &g_events[(start + i) % ABI_MAX_EVENTS];
            char esc_kind[48];
            char esc_detail[ABI_EVENT_MAX_LEN * 2 + 1];
            json_escape(ev->kind, esc_kind, sizeof(esc_kind));
            json_escape(ev->detail, esc_detail, sizeof(esc_detail));
            if (!abi_append(resp_buf, resp_cap, &off, 2,
                            "%s{\"seq\":%u,\"ts_ms\":%u,\"kind\":\"%s\",\"detail\":\"%s\"}",
                            (i > 0) ? "," : "",
                            ev->seq, ev->ts_ms, esc_kind, esc_detail)) {
                break;
            }
        }
        abi_append(resp_buf, resp_cap, &off, 0, "]}");
        return (int)off;
    }

    return fmt_err(resp_buf, resp_cap, cmd, "EINVAL", "unknown abi command");
}
