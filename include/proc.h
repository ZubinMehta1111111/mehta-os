#ifndef MEHTA_PROC_H
#define MEHTA_PROC_H

#include "types.h"

#define PROC_MAX_TASKS     16
#define PROC_NAME_MAX      24
#define PROC_KSTACK_SIZE   4096
#define PROC_QUANTUM_TICKS 1

struct registers;

typedef void (*kthread_fn_t)(void *arg);

typedef enum proc_state {
    PROC_UNUSED   = 0,
    PROC_RUNNING  = 1,
    PROC_READY    = 2,
    PROC_SLEEPING = 3,
    PROC_ZOMBIE   = 4
} proc_state_t;

typedef struct proc_info {
    uint32_t     pid;
    char         name[PROC_NAME_MAX];
    proc_state_t state;
    uint32_t     ticks;
    uint32_t     priority;
} proc_info_t;

typedef struct proc_sched_stats {
    bool     enabled;
    uint32_t current_pid;
    uint32_t quantum_ticks;
    uint32_t context_switches;
    uint32_t preemptions;
} proc_sched_stats_t;

void              proc_init(void);
void              proc_sched_enable(void);
void              proc_preempt_disable(void);
void              proc_preempt_enable(void);
int32_t           proc_spawn(const char *name, proc_state_t state, uint32_t priority);
int32_t           proc_spawn_kthread(const char *name, kthread_fn_t entry, void *arg, uint32_t priority);
bool              proc_is_protected(uint32_t pid);
bool              proc_kill(uint32_t pid);
void              proc_tick(void);
struct registers *proc_schedule(struct registers *regs);
void              proc_get_sched_stats(proc_sched_stats_t *out);
size_t            proc_list(proc_info_t *out, size_t max_items);
size_t            proc_count(void);
const char       *proc_state_str(proc_state_t s);

#endif
