#ifndef MEHTA_AI_H
#define MEHTA_AI_H

#include "types.h"

#define AI_ARENA_BYTES       65536u
#define AI_MAX_DIM           64u
#define AI_MAX_VECTOR        4096u
#define AI_MODEL_COUNT       3u
#define AI_TEXT_MAX          128u
#define AI_BENCH_DIM         16u
#define AI_BENCH_ITERATIONS  512u

typedef enum ai_err {
    AI_OK          = 0,
    AI_EINVAL      = -1,
    AI_ENOENT      = -2,
    AI_ENOMEM      = -3,
    AI_ENOTREADY   = -4
} ai_err_t;

typedef enum ai_model_id {
    AI_MODEL_XOR = 0,
    AI_MODEL_LINEAR = 1,
    AI_MODEL_BIGRAM = 2
} ai_model_id_t;

typedef struct ai_stats {
    bool     ready;
    uint32_t arena_bytes_used;
    uint32_t arena_bytes_total;
    uint32_t ops_executed;
    uint32_t jobs_completed;
    uint32_t last_job_ms;
    uint32_t total_macs;
    uint32_t models_loaded;
} ai_stats_t;

typedef struct ai_model {
    const char *name;
    const char *kind;
    uint32_t    params;
    uint32_t    input_dim;
    uint32_t    output_dim;
    const char *path;
    const char *manifest;
} ai_model_t;

typedef struct ai_result {
    ai_model_id_t id;
    const char   *model;
    int32_t       values[3];
    uint32_t      value_count;
    uint32_t      class_index;
    const char   *label;
    char          text[16];
    uint32_t      latency_ms;
    uint32_t      macs;
    uint32_t      job_id;
} ai_result_t;

typedef struct ai_bench_result {
    uint32_t dim;
    uint32_t macs;
    uint32_t latency_ms;
    uint32_t kmacs_per_sec;
    int32_t  checksum;
} ai_bench_result_t;

/* Reset the arena and counters, load built-in weights, and seed missing
 * /models manifests. Existing VFS entries are never overwritten.
 * Returns false if some manifests could not be created; inference still works.
 * The registered clock survives initialization. */
bool ai_init(void);
void ai_set_clock(uint32_t (*now_ms_fn)(void));
void ai_get_stats(ai_stats_t *out);
const ai_model_t *ai_get_model(uint32_t index);
const char *ai_strerror(ai_err_t err);

/* 16-byte-aligned bump allocation. Job scratch space is released after each job. */
void *ai_arena_alloc(uint32_t bytes);

/* Row-major tensors. Arithmetic saturates to the int32 range.
 * Invalid arguments return false without changing the output. */
bool ai_matmul_i32(const int32_t *a, const int32_t *b, int32_t *out,
                   uint32_t m, uint32_t k, uint32_t n);
bool ai_vec_add_i32(const int32_t *a, const int32_t *b, int32_t *out, uint32_t len);
bool ai_relu_i32(int32_t *v, uint32_t len);
bool ai_argmax_i32(const int32_t *v, uint32_t len, uint32_t *out_idx);

/* Synchronous inference. Failed requests do not create jobs. */
ai_err_t ai_run(const char *model, const char *input, ai_result_t *out);
/* Benchmark updates ops and MACs, but is not an inference job. */
ai_err_t ai_bench(ai_bench_result_t *out);

#endif
