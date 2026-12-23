/* Crash isolation (API 19, docs/APP_RULES.md): a fault in an app stops the app, not the radio.
 *
 * make_image.py points the data-abort, prefetch-abort and undefined-instruction entries of Icom's vector table
 * (literals at 0x20005030 / 0x2000502c / 0x20005024) at B-ICAT (hook.S). bicat_fault_check() decides: the fault
 * belongs to the app only if the CPU was running task code (User / System mode), the running RTX task is the app's
 * task, and - for an undefined instruction - it is not a VFP / NEON instruction (RTX enables the FPU lazily through
 * that trap; those go to Icom as before). Anything else goes to Icom's own handler unchanged.
 * For an app fault the exception returns into bicat_app_crashed() on the app's own task (System mode, interrupts on,
 * the app's stack reset): it shows what happened, cleans up like a normal app exit and ends the task.
 * Also here: the forced stop - an app that has not returned 3 s after should_stop is ended by B-ICAT's task.
 * Same approach as sq6emm's ICAP loader (MIT); written for B-ICAT from its description and behaviour.
 * Limits: an app that dies inside a service while holding a lock (SD card, display) leaves that lock held. */
#include <stdint.h>
#include "bicat_ctl.h"
#include "icom_addr.h"                    /* per firmware variant: ICOM_RAM_* moved in 1.41 (bicat/bind/fwaddr.py RAM) */
#include "bicat.h"
#include "bind_table_idx.h"
#include "bicat_ready.h"

#define RTX_RUN     (*(const uint8_t *const volatile *)ICOM_RAM_RTX_RUN)   /* os_tsk.run: running TCB (E140)        */
#define RTX_TCB(id) (*(const uint32_t *)(0x204b9f30u + (id) * 4u))    /* os_active_TCB[id - 1]                 */

#include <stddef.h>
_Static_assert(offsetof(struct bicat_ctl, app_stack_lo) == 0x29c && offsetof(struct bicat_ctl, app_stack_size) == 0x2a0,
               "hook.S bicat_fault_resume uses these offsets");
void bicat_app_finish(uint32_t state);
void bicat_app_exit_self(void);

static int fpu_insn(uint32_t pc, uint32_t thumb)
{
    uint32_t i;
    if (thumb) {
        uint16_t h = *(const uint16_t *)pc;
        if ((h >> 11) < 0x1du) return 0;                                   /* 16-bit Thumb: not a coprocessor op */
        i = (uint32_t)h << 16 | *(const uint16_t *)(pc + 2);
        if ((i & 0xef000000u) == 0xef000000u || (i & 0xff100000u) == 0xf9000000u) return 1;   /* Advanced SIMD */
    } else {
        i = *(const uint32_t *)pc;
        if ((i & 0xfe000000u) == 0xf2000000u || (i & 0xff100000u) == 0xf4000000u) return 1;   /* Advanced SIMD */
    }
    return (i & 0x0c000000u) == 0x0c000000u && ((i >> 9) & 7u) == 5u;     /* coprocessor 10 / 11 (VFP)          */
}

/* abort mode, from hook.S. kind 0 data abort, 1 prefetch abort, 2 undefined. 1 = the app's fault */
int bicat_fault_check(uint32_t kind, uint32_t lr, uint32_t spsr, uint32_t fsr, uint32_t far)
{
    extern volatile uint32_t bicat_ready;
    if (bicat_ready != BICAT_READY_MAGIC) return 0;                        /* not initialised: Icom's handler   */
    struct bicat_ctl *c = &bicat_ctl;
    uint32_t m = spsr & 0x1fu, thumb = spsr & 0x20u;
    if (m != 0x10u && m != 0x1fu) return 0;                                /* interrupt / kernel code: Icom's   */
    const uint8_t *tcb = RTX_RUN;
    if (c->app_state != 2 || !c->app_task || !tcb || tcb[3] != c->app_task) return 0;
    uint32_t pc = kind == 0 ? lr - 8u : kind == 1 ? lr - 4u : lr - (thumb ? 2u : 4u);
    if (kind == 2 && fpu_insn(pc, thumb)) return 0;
    c->fault_kind = kind; c->fault_pc = pc; c->fault_addr = kind == 2 ? 0 : far; c->fault_fsr = fsr;
    c->app_faults++; c->app_state = 5;
    return 1;
}

static char *hex(char *p, uint32_t v) { *p++ = '0'; *p++ = 'x'; for (int s = 28; s >= 0; s -= 4) *p++ = "0123456789abcdef"[v >> s & 15u]; return p; }
static char *str(char *p, const char *s) { while (*s) *p++ = *s++; return p; }

static void say(const char *what, int detail)
{
    struct bicat_ctl *c = &bicat_ctl;
    static const char *const kinds[] = { "data abort", "prefetch abort", "undefined instruction" };
    char *p = bicat_con[0];
    p = str(p, "B-ICAT: "); for (int i = 0; c->app_file[i] && i < 12; i++) *p++ = c->app_file[i];
    p = str(p, what); *p = 0;
    p = bicat_con[1];
    if (detail) {
        p = str(p, kinds[c->fault_kind > 2 ? 2 : c->fault_kind]); p = str(p, " at "); p = hex(p, c->fault_pc);
        if (c->fault_kind != 2) { p = str(p, " addr "); p = hex(p, c->fault_addr); }
    } else p = str(p, "did not stop within 3 s");
    *p = 0;
    p = str(bicat_con[2], "The radio is unaffected."); *p = 0;
    for (int k = 3; k < CON_LINES; k++) bicat_con[k][0] = 0;
    bicat_con_gen++;
}

/* the app's task, after the exception returned here (hook.S bicat_fault_resume) */
void bicat_app_crashed(void)
{
    say(" stopped by a fault", 1);
    bicat_app_finish(4);
    bicat_app_exit_self();
}

/* B-ICAT's task, every tick: an app that ignores should_stop is ended after 3 s */
void bicat_app_watchdog(struct bicat_ctl *c)
{
    static uint32_t since;
    if (!(c->app_stop && c->app_state == 2 && c->app_task)) { since = 0; return; }
    if (!since) { since = c->heartbeat | 1u; return; }
    if (c->heartbeat - since < 60u) return;                               /* 3 s at 20 Hz                       */
    since = 0;
    uint32_t tcb = RTX_TCB(c->app_task);
    c->app_state = 5;
    if (tcb) ((uint32_t (*)(uint32_t))bicat_bind_addr(BIND_IDX_OSTHREADTERMINATE))(tcb);
    c->app_kills++;
    say(" ended", 0);
    bicat_app_finish(4);
}
