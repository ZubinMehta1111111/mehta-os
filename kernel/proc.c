#include "proc.h"
#include "arch.h"
#include "kstring.h"

/* Ring-0 IRQ stack frame pushed by CPU + irq_common_stub (56 bytes).
 * Matches the prefix of registers_t through eflags. */
typedef struct kthread_frame {
    uint32_t ds;
    uint32_t edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags;
} kthread_frame_t;

typedef struct kthread_ctx {
    bool              has_context;
    struct registers *saved_esp;
    kthread_fn_t      entry;
    void             *arg;
    volatile uint32_t work_iters;
} kthread_ctx_t;

static proc_info_t      g_procs[PROC_MAX_TASKS];
static kthread_ctx_t    g_ctx[PROC_MAX_TASKS];
static uint8_t          g_kstacks[PROC_MAX_TASKS][PROC_KSTACK_SIZE] __attribute__((aligned(16)));
static uint32_t         g_next_pid = 1;
static int              g_current_slot = -1;
static bool             g_sched_enabled = false;
static volatile uint32_t g_preempt_depth = 0;
static uint32_t         g_context_switches = 0;
static uint32_t         g_preemptions = 0;
static uint32_t         g_slice_ticks = 0;

static uint32_t irq_save(void) {
#ifndef MEHTA_HOST_TEST
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    return flags;
#else
    return 0;
#endif
}

static void irq_restore(uint32_t flags) {
#ifndef MEHTA_HOST_TEST
    __asm__ volatile ("pushl %0; popfl" :: "r"(flags) : "memory", "cc");
#else
    (void)flags;
#endif
}

static void default_kthread_worker(void *arg) {
    size_t slot = (size_t)(uintptr_t)arg;
    for (;;) {
        if (slot < PROC_MAX_TASKS) {
            g_ctx[slot].work_iters++;
        }
#ifndef MEHTA_HOST_TEST
        __asm__ volatile ("hlt");
#else
        break;
#endif
    }
}

static void proc_kthread_trampoline(void) {
    int slot = g_current_slot;
    kthread_fn_t fn = NULL;
    void *arg = NULL;
    if (slot >= 0 && slot < PROC_MAX_TASKS) {
        fn  = g_ctx[slot].entry;
        arg = g_ctx[slot].arg;
    }
    if (fn) {
        fn(arg);
    }

    /* If a kernel thread ever returns, mark it zombie and wait to be preempted off */
    uint32_t flags = irq_save();
    if (slot >= 0 && slot < PROC_MAX_TASKS) {
        g_procs[slot].state = PROC_ZOMBIE;
        g_ctx[slot].has_context = false;
    }
    irq_restore(flags);

    for (;;) {
#ifndef MEHTA_HOST_TEST
        __asm__ volatile ("sti; hlt");
#else
        break;
#endif
    }
}

static void init_kthread_stack(size_t slot, kthread_fn_t entry, void *arg) {
    uint8_t *top = &g_kstacks[slot][PROC_KSTACK_SIZE];
    kthread_frame_t *frame = (kthread_frame_t *)(top - sizeof(kthread_frame_t));
    kmemset(frame, 0, sizeof(*frame));
    frame->ds     = 0x10u;
    frame->int_no = 32u;
    frame->eip    = (uint32_t)(uintptr_t)proc_kthread_trampoline;
    frame->cs     = 0x08u;
    frame->eflags = 0x202u; /* IF=1, reserved bit 1=1 */

    g_ctx[slot].has_context = true;
    g_ctx[slot].saved_esp   = (struct registers *)frame;
    g_ctx[slot].entry       = entry;
    g_ctx[slot].arg         = arg;
    g_ctx[slot].work_iters  = 0;
}

void proc_init(void) {
    uint32_t flags = irq_save();
    kmemset(g_procs, 0, sizeof(g_procs));
    kmemset(g_ctx, 0, sizeof(g_ctx));
    g_next_pid = 1;
    g_current_slot = -1;
    g_sched_enabled = false;
    g_preempt_depth = 0;
    g_context_switches = 0;
    g_preemptions = 0;
    g_slice_ticks = 0;
    irq_restore(flags);

    proc_spawn("init",   PROC_RUNNING,  1);
    proc_spawn("shell",  PROC_RUNNING,  2);
    proc_spawn("sysmon", PROC_SLEEPING, 3);

    /* Boot execution context belongs to PID 2 (shell, slot 1) */
    g_ctx[1].has_context = true;
}

void proc_sched_enable(void) {
    uint32_t flags = irq_save();
    g_current_slot = 1; /* shell (PID 2) */
    g_ctx[1].has_context = true;

    /* Promote sysmon (PID 3, slot 2) to a live preemptive kernel thread */
    if (g_procs[2].state != PROC_UNUSED && g_procs[2].pid == 3) {
        g_procs[2].state = PROC_READY;
        init_kthread_stack(2, default_kthread_worker, (void *)(uintptr_t)2);
    }

    g_slice_ticks = 0;
    g_sched_enabled = true;
    irq_restore(flags);
}

void proc_preempt_disable(void) {
    uint32_t flags = irq_save();
    g_preempt_depth++;
    irq_restore(flags);
}

void proc_preempt_enable(void) {
    uint32_t flags = irq_save();
    if (g_preempt_depth > 0) {
        g_preempt_depth--;
    }
    irq_restore(flags);
}

int32_t proc_spawn_kthread(const char *name, kthread_fn_t entry, void *arg, uint32_t priority) {
    if (!name || name[0] == '\0' || !entry) return -1;

    uint32_t flags = irq_save();
    int32_t result = -1;
    for (size_t i = 0; i < PROC_MAX_TASKS; i++) {
        if (g_procs[i].state == PROC_UNUSED) {
            g_procs[i].pid      = g_next_pid++;
            kstrncpy(g_procs[i].name, name, PROC_NAME_MAX - 1);
            g_procs[i].name[PROC_NAME_MAX - 1] = '\0';
            g_procs[i].state    = PROC_READY;
            g_procs[i].ticks    = 0;
            g_procs[i].priority = priority;
            init_kthread_stack(i, entry, arg);
            result = (int32_t)g_procs[i].pid;
            break;
        }
    }
    irq_restore(flags);
    return result;
}

int32_t proc_spawn(const char *name, proc_state_t state, uint32_t priority) {
    if (!name || name[0] == '\0' || state == PROC_UNUSED) return -1;

    uint32_t flags = irq_save();
    int32_t result = -1;
    for (size_t i = 0; i < PROC_MAX_TASKS; i++) {
        if (g_procs[i].state == PROC_UNUSED) {
            g_procs[i].pid      = g_next_pid++;
            kstrncpy(g_procs[i].name, name, PROC_NAME_MAX - 1);
            g_procs[i].name[PROC_NAME_MAX - 1] = '\0';
            g_procs[i].state    = state;
            g_procs[i].ticks    = 0;
            g_procs[i].priority = priority;
            kmemset(&g_ctx[i], 0, sizeof(g_ctx[i]));
            /* When the preemptive scheduler is active, READY tasks get a real kernel thread */
            if (g_sched_enabled && state == PROC_READY) {
                init_kthread_stack(i, default_kthread_worker, (void *)(uintptr_t)i);
            }
            result = (int32_t)g_procs[i].pid;
            break;
        }
    }
    irq_restore(flags);
    return result;
}

bool proc_is_protected(uint32_t pid) {
    /* Protect PID 1 (init) and PID 2 (shell) */
    return (pid == 1 || pid == 2);
}

bool proc_kill(uint32_t pid) {
    if (pid == 0 || proc_is_protected(pid)) return false;

    uint32_t flags = irq_save();
    bool killed = false;
    for (size_t i = 0; i < PROC_MAX_TASKS; i++) {
        if (g_procs[i].state != PROC_UNUSED && g_procs[i].pid == pid) {
            if ((int)i == g_current_slot) {
                /* Do not free our own active stack mid-call */
                g_procs[i].state = PROC_ZOMBIE;
                g_ctx[i].has_context = false;
            } else {
                kmemset(&g_procs[i], 0, sizeof(g_procs[i]));
                kmemset(&g_ctx[i], 0, sizeof(g_ctx[i]));
            }
            killed = true;
            break;
        }
    }
    irq_restore(flags);
    return killed;
}

void proc_tick(void) {
    if (!g_sched_enabled) {
        for (size_t i = 0; i < PROC_MAX_TASKS; i++) {
            if (g_procs[i].state == PROC_RUNNING) {
                g_procs[i].ticks++;
            }
        }
        return;
    }

    if (g_current_slot >= 0 && g_current_slot < PROC_MAX_TASKS &&
        g_procs[g_current_slot].state == PROC_RUNNING) {
        g_procs[g_current_slot].ticks++;
    }
    /* Keep init (PID 1, slot 0) supervisor ticks advancing as well */
    if (g_procs[0].state == PROC_RUNNING && g_current_slot != 0) {
        g_procs[0].ticks++;
    }
}

struct registers *proc_schedule(struct registers *regs) {
    if (!g_sched_enabled || !regs || g_preempt_depth > 0 || g_current_slot < 0) {
        return regs;
    }

    int cur = g_current_slot;
    g_ctx[cur].saved_esp = regs;

    g_slice_ticks++;
    if (g_slice_ticks < PROC_QUANTUM_TICKS && g_procs[cur].state == PROC_RUNNING) {
        return regs;
    }
    g_slice_ticks = 0;

    int next = -1;
    for (int step = 1; step <= PROC_MAX_TASKS; step++) {
        int idx = (cur + step) % PROC_MAX_TASKS;
        if (g_ctx[idx].has_context &&
            (g_procs[idx].state == PROC_READY || g_procs[idx].state == PROC_RUNNING)) {
            next = idx;
            break;
        }
    }

    if (next < 0 || next == cur || !g_ctx[next].saved_esp) {
        return regs;
    }

    if (g_procs[cur].state == PROC_RUNNING) {
        g_procs[cur].state = PROC_READY;
    }
    g_procs[next].state = PROC_RUNNING;
    g_current_slot = next;
    g_context_switches++;
    g_preemptions++;
    return g_ctx[next].saved_esp;
}

void proc_get_sched_stats(proc_sched_stats_t *out) {
    if (!out) return;
    uint32_t flags = irq_save();
    out->enabled          = g_sched_enabled;
    out->current_pid      = (g_current_slot >= 0 && g_current_slot < PROC_MAX_TASKS)
                            ? g_procs[g_current_slot].pid : 0;
    out->quantum_ticks    = PROC_QUANTUM_TICKS;
    out->context_switches = g_context_switches;
    out->preemptions      = g_preemptions;
    irq_restore(flags);
}

size_t proc_list(proc_info_t *out, size_t max_items) {
    uint32_t flags = irq_save();
    size_t count = 0;
    for (size_t i = 0; i < PROC_MAX_TASKS && count < max_items; i++) {
        if (g_procs[i].state != PROC_UNUSED) {
            if (out) out[count] = g_procs[i];
            count++;
        }
    }
    irq_restore(flags);
    return count;
}

size_t proc_count(void) {
    uint32_t flags = irq_save();
    size_t count = 0;
    for (size_t i = 0; i < PROC_MAX_TASKS; i++) {
        if (g_procs[i].state != PROC_UNUSED) count++;
    }
    irq_restore(flags);
    return count;
}

const char *proc_state_str(proc_state_t s) {
    switch (s) {
        case PROC_RUNNING:  return "RUNNING";
        case PROC_READY:    return "READY";
        case PROC_SLEEPING: return "SLEEPING";
        case PROC_ZOMBIE:   return "ZOMBIE";
        default:            return "UNUSED";
    }
}
