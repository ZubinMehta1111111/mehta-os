#include "ai.h"
#include "kstring.h"
#include "proc.h"
#include "vfs.h"

#define AI_MIN_I32 (-2147483647 - 1)
#define AI_MAX_I32 2147483647
#define LM_VOCAB   16u
#define LM_STEPS   8u

static uint8_t g_arena[AI_ARENA_BYTES] __attribute__((aligned(16)));
static ai_stats_t g_stats = { false, 0, AI_ARENA_BYTES, 0, 0, 0, 0, 0 };
static uint32_t (*g_clock)(void) = NULL;
static uint32_t g_job_seq = 0;
static volatile int32_t g_bench_sink = 0;

/* XOR: relu(x1 + x2) - 2 * relu(x1 + x2 - 1). Matrices are row-major. */
static const int32_t xor_w1[4] = { 1, 1, 1, 1 };
static const int32_t xor_b1[2] = { 0, -1 };
static const int32_t xor_w2[2] = { 1, -2 };
static const int32_t xor_b2[1] = { 0 };

/* Q8 linear classifier. Columns are classes: low, normal, high.
 * low wins when the feature sum < 80; high wins when the sum > 160. */
static const int32_t lin_w[12] = {
    -64, 0, 64,
    -64, 0, 64,
    -64, 0, 64,
    -64, 0, 64
};
static const int32_t lin_b[3] = { 5120, 0, -10240 };
static const char *const lin_labels[3] = { "low", "normal", "high" };

/* Q8 character bigram scores. */
static const char lm_vocab[LM_VOCAB + 1] = "aehiklmnorstwy .";
static const int32_t lm_w[LM_VOCAB * LM_VOCAB] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 192, 4, /* 'a' -> ' ' */
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 192, /* 'e' -> '.' */
    4, 192, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* 'h' -> 'e' */
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 192, 4, 4, 4, 4, 4, /* 'i' -> 's' */
    4, 192, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* 'k' -> 'e' */
    4, 4, 4, 4, 4, 4, 4, 4, 192, 4, 4, 4, 4, 4, 4, 4, /* 'l' -> 'o' */
    4, 192, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* 'm' -> 'e' */
    4, 192, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* 'n' -> 'e' */
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 192, 4, /* 'o' -> ' ' */
    4, 192, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* 'r' -> 'e' */
    4, 192, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* 's' -> 'e' */
    192, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* 't' -> 'a' */
    4, 4, 4, 192, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* 'w' -> 'i' */
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 192, /* 'y' -> '.' */
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 192, 4, 4, 4, /* ' ' -> 'w' */
    4, 4, 4, 4, 4, 4, 192, 4, 4, 4, 4, 4, 4, 4, 4, 4, /* '.' -> 'm' */
};

static const ai_model_t g_models[AI_MODEL_COUNT] = {
    { "tiny-mlp-xor", "mlp", 9, 2, 1, "/models/tiny-mlp-xor",
      "name=tiny-mlp-xor\nkind=mlp\nformat=int32\ninput=x1,x2 (binary)\noutput=xor\nweights=builtin\n" },
    { "tiny-linear-classifier", "linear", 15, 4, 3, "/models/tiny-linear-classifier",
      "name=tiny-linear-classifier\nkind=linear\nformat=q8\ninput=4 csv int32\noutput=low,normal,high\nweights=builtin\n" },
    { "tiny-bigram-lm", "bigram-lm", LM_VOCAB * LM_VOCAB, 1, LM_VOCAB, "/models/tiny-bigram-lm",
      "name=tiny-bigram-lm\nkind=bigram-lm\nformat=q8\nvocab=aehiklmnorstwy .\noutput=greedy completion\nweights=builtin\n" }
};

static int32_t *p_xor_w1, *p_xor_b1, *p_xor_w2, *p_xor_b2;
static int32_t *p_lin_w, *p_lin_b, *p_lm_w;

static uint32_t ai_now(void) { return g_clock ? g_clock() : 0; }

static uint32_t add_count(uint32_t a, uint32_t b) {
    return (0xFFFFFFFFu - a < b) ? 0xFFFFFFFFu : a + b;
}

static int32_t sat32(int64_t v) {
    if (v > AI_MAX_I32) return AI_MAX_I32;
    if (v < AI_MIN_I32) return AI_MIN_I32;
    return (int32_t)v;
}

void ai_set_clock(uint32_t (*now_ms_fn)(void)) {
    g_clock = now_ms_fn;
}

void ai_get_stats(ai_stats_t *out) {
    if (!out) return;
    proc_preempt_disable();
    *out = g_stats;
    proc_preempt_enable();
}

const ai_model_t *ai_get_model(uint32_t index) {
    return (g_stats.ready && index < AI_MODEL_COUNT) ? &g_models[index] : NULL;
}

const char *ai_strerror(ai_err_t err) {
    switch (err) {
        case AI_OK:        return "OK";
        case AI_ENOENT:    return "ENOENT";
        case AI_ENOMEM:    return "ENOMEM";
        case AI_ENOTREADY: return "ENOTREADY";
        default:           return "EINVAL";
    }
}

void *ai_arena_alloc(uint32_t bytes) {
    if (bytes == 0 || bytes > AI_ARENA_BYTES) return NULL;
    uint32_t aligned = (bytes + 15u) & ~15u;
    if (aligned > AI_ARENA_BYTES - g_stats.arena_bytes_used) return NULL;
    void *p = &g_arena[g_stats.arena_bytes_used];
    g_stats.arena_bytes_used += aligned;
    return p;
}

static int32_t *alloc_i32(uint32_t count) {
    if (count == 0 || count > AI_ARENA_BYTES / sizeof(int32_t)) return NULL;
    return (int32_t *)ai_arena_alloc(count * (uint32_t)sizeof(int32_t));
}

static int32_t *load_weights(const int32_t *src, uint32_t count) {
    int32_t *dst = alloc_i32(count);
    if (dst) kmemcpy(dst, src, count * sizeof(int32_t));
    return dst;
}

static bool overlaps(const int32_t *out, uint32_t out_n, const int32_t *in, uint32_t in_n) {
    uintptr_t a = (uintptr_t)out, b = (uintptr_t)in;
    uintptr_t ae = a + (uintptr_t)out_n * sizeof(int32_t);
    uintptr_t be = b + (uintptr_t)in_n * sizeof(int32_t);
    return a < be && b < ae;
}

bool ai_matmul_i32(const int32_t *a, const int32_t *b, int32_t *out,
                   uint32_t m, uint32_t k, uint32_t n) {
    if (!a || !b || !out || !m || !k || !n) return false;
    if (m > AI_MAX_DIM || k > AI_MAX_DIM || n > AI_MAX_DIM) return false;
    if (overlaps(out, m * n, a, m * k) || overlaps(out, m * n, b, k * n)) return false;

    proc_preempt_disable();
    for (uint32_t i = 0; i < m; i++) {
        for (uint32_t j = 0; j < n; j++) {
            int64_t acc = 0;
            for (uint32_t t = 0; t < k; t++) {
                acc += (int64_t)a[i * k + t] * (int64_t)b[t * n + j];
                /* Keep the wide accumulator safe for the next int32 product. */
                if (acc > 1152921504606846976LL) acc = 1152921504606846976LL;
                if (acc < -1152921504606846976LL) acc = -1152921504606846976LL;
            }
            out[i * n + j] = sat32(acc);
        }
    }
    g_stats.ops_executed = add_count(g_stats.ops_executed, 1);
    g_stats.total_macs = add_count(g_stats.total_macs, m * k * n);
    proc_preempt_enable();
    return true;
}

bool ai_vec_add_i32(const int32_t *a, const int32_t *b, int32_t *out, uint32_t len) {
    if (!a || !b || !out || len == 0 || len > AI_MAX_VECTOR) return false;
    proc_preempt_disable();
    for (uint32_t i = 0; i < len; i++) out[i] = sat32((int64_t)a[i] + (int64_t)b[i]);
    g_stats.ops_executed = add_count(g_stats.ops_executed, 1);
    proc_preempt_enable();
    return true;
}

bool ai_relu_i32(int32_t *v, uint32_t len) {
    if (!v || len == 0 || len > AI_MAX_VECTOR) return false;
    proc_preempt_disable();
    for (uint32_t i = 0; i < len; i++) if (v[i] < 0) v[i] = 0;
    g_stats.ops_executed = add_count(g_stats.ops_executed, 1);
    proc_preempt_enable();
    return true;
}

bool ai_argmax_i32(const int32_t *v, uint32_t len, uint32_t *out_idx) {
    if (!v || !out_idx || len == 0 || len > AI_MAX_VECTOR) return false;
    proc_preempt_disable();
    uint32_t best = 0;
    for (uint32_t i = 1; i < len; i++) if (v[i] > v[best]) best = i;
    *out_idx = best;
    g_stats.ops_executed = add_count(g_stats.ops_executed, 1);
    proc_preempt_enable();
    return true;
}

bool ai_init(void) {
    proc_preempt_disable();
    kmemset(g_arena, 0, sizeof(g_arena));
    kmemset(&g_stats, 0, sizeof(g_stats));
    g_stats.arena_bytes_total = AI_ARENA_BYTES;
    g_job_seq = 0;

    p_xor_w1 = load_weights(xor_w1, 4);
    p_xor_b1 = load_weights(xor_b1, 2);
    p_xor_w2 = load_weights(xor_w2, 2);
    p_xor_b2 = load_weights(xor_b2, 1);
    p_lin_w  = load_weights(lin_w, 12);
    p_lin_b  = load_weights(lin_b, 3);
    p_lm_w   = load_weights(lm_w, LM_VOCAB * LM_VOCAB);
    if (!p_xor_w1 || !p_xor_b1 || !p_xor_w2 || !p_xor_b2 ||
        !p_lin_w || !p_lin_b || !p_lm_w) {
        g_stats.arena_bytes_used = 0;
        proc_preempt_enable();
        return false;
    }
    g_stats.models_loaded = AI_MODEL_COUNT;
    g_stats.ready = true;

    bool seeded = true;
    static vfs_stat_t st;
    vfs_err_t e = vfs_stat("/models", &st);
    if (e == VFS_ERR_NOTFOUND) e = vfs_mkdir("/models");
    else if (e == VFS_OK && st.type != VFS_DIR) e = VFS_ERR_NOTDIR;

    if (e != VFS_OK) {
        seeded = false;
    } else {
        for (uint32_t i = 0; i < AI_MODEL_COUNT; i++) {
            e = vfs_stat(g_models[i].path, &st);
            if (e == VFS_ERR_NOTFOUND) {
                e = vfs_write(g_models[i].path, g_models[i].manifest,
                              kstrlen(g_models[i].manifest));
            } else if (e == VFS_OK && st.type != VFS_FILE) {
                e = VFS_ERR_ISDIR;
            }
            if (e != VFS_OK) seeded = false;
        }
    }
    proc_preempt_enable();
    return seeded;
}

static bool is_ws(char c) { return c == ' ' || c == '\t'; }

static const char *trim_bounds(const char *s, size_t *len) {
    while (is_ws(*s)) s++;
    size_t n = kstrlen(s);
    while (n > 0 && is_ws(s[n - 1])) n--;
    *len = n;
    return s;
}

static bool parse_csv(const char *s, int32_t *out, uint32_t expected) {
    size_t len;
    s = trim_bounds(s, &len);
    if (len == 0 || len > AI_TEXT_MAX) return false;
    size_t p = 0;
    for (uint32_t i = 0; i < expected; i++) {
        while (p < len && is_ws(s[p])) p++;
        bool neg = false;
        if (p < len && (s[p] == '-' || s[p] == '+')) {
            neg = s[p] == '-';
            p++;
        }
        size_t start = p;
        uint32_t v = 0;
        uint32_t limit = neg ? 2147483648u : 2147483647u;
        while (p < len && s[p] >= '0' && s[p] <= '9') {
            uint32_t d = (uint32_t)(s[p] - '0');
            if (v > (limit - d) / 10u) return false;
            v = v * 10u + d;
            p++;
        }
        if (p == start) return false;
        if (neg) out[i] = (v == 2147483648u) ? AI_MIN_I32 : -(int32_t)v;
        else out[i] = (int32_t)v;
        while (p < len && is_ws(s[p])) p++;
        if (i + 1 < expected) {
            if (p >= len || s[p] != ',') return false;
            p++;
        } else if (p != len) {
            return false;
        }
    }
    return true;
}

static int32_t lm_index(char c) {
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    for (uint32_t i = 0; i < LM_VOCAB; i++) if (lm_vocab[i] == c) return (int32_t)i;
    return -1;
}

static ai_err_t run_locked(const char *model, const char *input, ai_result_t *out) {
    if (!model || !*model || !out) return AI_EINVAL;
    if (!g_stats.ready) return AI_ENOTREADY;

    uint32_t id = 0;
    while (id < AI_MODEL_COUNT && kstrcmp(model, g_models[id].name) != 0) id++;
    if (id == AI_MODEL_COUNT) return AI_ENOENT;
    if (!input) return AI_EINVAL;

    int32_t parsed[4];
    int32_t last = -1;
    if (id == AI_MODEL_BIGRAM) {
        size_t len;
        const char *s = trim_bounds(input, &len);
        if (len == 0 || len > AI_TEXT_MAX) return AI_EINVAL;
        for (size_t i = 0; i < len; i++) {
            last = lm_index(s[i]);
            if (last < 0) return AI_EINVAL;
        }
    } else {
        if (!parse_csv(input, parsed, g_models[id].input_dim)) return AI_EINVAL;
        if (id == AI_MODEL_XOR) {
            for (uint32_t i = 0; i < 2; i++)
                if (parsed[i] != 0 && parsed[i] != 1) return AI_EINVAL;
        }
    }

    uint32_t start = ai_now();
    uint32_t mark = g_stats.arena_bytes_used;
    kmemset(out, 0, sizeof(*out));
    out->id = (ai_model_id_t)id;
    out->model = g_models[id].name;
    out->label = "";

    bool ok = true;
    ai_err_t err = AI_OK;
    uint32_t macs = 0;

    if (id == AI_MODEL_XOR) {
        int32_t *h = alloc_i32(2);
        int32_t *y = alloc_i32(1);
        if (!h || !y) err = AI_ENOMEM;
        else {
            ok = ai_matmul_i32(parsed, p_xor_w1, h, 1, 2, 2) &&
                 ai_vec_add_i32(h, p_xor_b1, h, 2) &&
                 ai_relu_i32(h, 2) &&
                 ai_matmul_i32(h, p_xor_w2, y, 1, 2, 1) &&
                 ai_vec_add_i32(y, p_xor_b2, y, 1);
            if (ok) {
                out->values[0] = y[0];
                out->value_count = 1;
            }
            macs = 6;
        }
    } else if (id == AI_MODEL_LINEAR) {
        int32_t *y = alloc_i32(3);
        if (!y) err = AI_ENOMEM;
        else {
            ok = ai_matmul_i32(parsed, p_lin_w, y, 1, 4, 3) &&
                 ai_vec_add_i32(y, p_lin_b, y, 3) &&
                 ai_argmax_i32(y, 3, &out->class_index);
            if (ok) {
                for (uint32_t i = 0; i < 3; i++) out->values[i] = y[i];
                out->value_count = 3;
                out->label = lin_labels[out->class_index];
            }
            macs = 12;
        }
    } else {
        int32_t *onehot = alloc_i32(LM_VOCAB);
        int32_t *scores = alloc_i32(LM_VOCAB);
        if (!onehot || !scores) err = AI_ENOMEM;
        else {
            uint32_t n = 0;
            for (; n < LM_STEPS; n++) {
                kmemset(onehot, 0, LM_VOCAB * sizeof(int32_t));
                onehot[last] = 1;
                uint32_t next = 0;
                ok = ai_matmul_i32(onehot, p_lm_w, scores, 1, LM_VOCAB, LM_VOCAB) &&
                     ai_argmax_i32(scores, LM_VOCAB, &next);
                if (!ok) break;
                out->text[n] = lm_vocab[next];
                last = (int32_t)next;
                macs += LM_VOCAB * LM_VOCAB;
                if (out->text[n] == '.') { n++; break; }
            }
            out->text[n] = '\0';
        }
    }

    g_stats.arena_bytes_used = mark;
    if (err != AI_OK) return err;
    if (!ok) return AI_EINVAL;

    out->macs = macs;
    out->latency_ms = ai_now() - start;
    g_job_seq++;
    out->job_id = g_job_seq;
    g_stats.jobs_completed = add_count(g_stats.jobs_completed, 1);
    g_stats.last_job_ms = out->latency_ms;
    return AI_OK;
}

ai_err_t ai_run(const char *model, const char *input, ai_result_t *out) {
    proc_preempt_disable();
    ai_err_t e = run_locked(model, input, out);
    proc_preempt_enable();
    return e;
}

ai_err_t ai_bench(ai_bench_result_t *out) {
    if (!out) return AI_EINVAL;
    proc_preempt_disable();
    if (!g_stats.ready) {
        proc_preempt_enable();
        return AI_ENOTREADY;
    }
    uint32_t mark = g_stats.arena_bytes_used;
    const uint32_t d = AI_BENCH_DIM;
    int32_t *a = alloc_i32(d * d);
    int32_t *b = alloc_i32(d * d);
    int32_t *c = alloc_i32(d * d);
    if (!a || !b || !c) {
        g_stats.arena_bytes_used = mark;
        proc_preempt_enable();
        return AI_ENOMEM;
    }
    for (uint32_t i = 0; i < d * d; i++) {
        a[i] = (int32_t)(i % 7u) - 3;
        b[i] = (int32_t)(i % 5u) - 2;
    }

    uint32_t start = ai_now();
    bool ok = true;
    int32_t checksum = 0;
    for (uint32_t it = 0; it < AI_BENCH_ITERATIONS && ok; it++) {
        ok = ai_matmul_i32(a, b, c, d, d, d);
        if (ok) {
            checksum = c[it % (d * d)];
            g_bench_sink = checksum;
            /* Feed a bounded value back so every iteration performs real work. */
            a[0] = (checksum % 5);
        }
    }
    uint32_t elapsed = ai_now() - start;
    g_stats.arena_bytes_used = mark;
    proc_preempt_enable();
    if (!ok) return AI_EINVAL;

    out->dim = d;
    out->macs = d * d * d * AI_BENCH_ITERATIONS;
    out->latency_ms = elapsed;
    /* 1000 MACs per kilomac: (macs / 1000) / (ms / 1000) = macs / ms.
     * Use 1 ms when the clock reports a sub-millisecond or sub-tick run. */
    out->kmacs_per_sec = out->macs / (elapsed ? elapsed : 1u);
    out->checksum = checksum;
    return AI_OK;
}
