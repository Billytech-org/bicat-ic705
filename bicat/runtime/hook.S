@ B-ICAT entry block (fixed layout at 0x2036a000, ARM state). Icom call sites patched by make_image_own.py (each one
@ checked against the stock bytes first) branch to these fixed slots. Addresses below are 705E140's; every Icom
@ address in the code is an ICOM_* name from icom_addr.h, generated per firmware variant (E140, J140: docs/J140.md):
@ 0x00  b bicat_audio_hook      RX audio: Icom's "bl 0x2010fb38" at 0x2010ff8c
@ 0x04  .word control block     (tools: rate select, counters)
@ 0x08  'BCAT', 0x0c runtime version
@ 0x10  b bicat_tx_audio_hook   TX audio: Icom's "bl 0x201f5a00" at 0x2010026c (36 samples of WLAN TX audio)
@ 0x14  b bicat_modsrc_hook     modulation source: Icom's "ldrb r0,[r0,r1]" at 0x20060c38
@ 0x1c  b bicat_mic_hook         microphone: Icom's "bl 0x200ff8b8" at 0x200ffe18 (r0 = 36 s16, first DX_REC word)
@ 0x20  b bicat_recstart_hook    QSO recorder start (0x200bca80 "mov r3, #1" before the flag store): r3 = 0 while
@                               an app has paused Icom's recorder (B-ICAT API 7), so nothing starts
@ 0x18  b bicat_afgate_hook     receive-audio gate: Icom's "ldrb r5,[r6,#0x2fc]" at 0x2011b624 (FUN_2011b5dc)
@ 0x24  b bicat_touch_hook      touch read: Icom's "bl 0x20108634" at 0x201086f8 (FUN_201086e0, panel input task)
@ 0x28  b bicat_key_hook        key scan:   Icom's "bl 0x2007ef78" at 0x2007f0cc (FUN_2007f06c)
@ 0x2c  b bicat_keyhold_hook    key hold:   Icom's "bl 0x2007ee08" at 0x2007f0e0 (FUN_2007f06c)
@ 0x30  b bicat_civ_hook        CI-V unknown command: Icom's "bl 0x2001afec" (NG sender) at 0x2001b6ec
@ 0x34  b bicat_dabt_hook       data abort:      vector literal 0x20005030 (Icom's handler 0x20005188), crash.c
@ 0x38  b bicat_pabt_hook       prefetch abort:  vector literal 0x2000502c (Icom's handler 0x20005150)
@ 0x3c  b bicat_und_hook        undefined instr: vector literal 0x20005024 (Icom's handler 0x200050dc)
@ 0x40  b bicat_irq_hook        IRQ: vector literal 0x20005038 (Icom's handler 0x200051c8), CPU sampler (stats.c)
@ 0x44  b bicat_region_hook     band plan, patched in 705J140 only: Icom's region function entry "mov r0,#0" at
@                               0x200984a0 (J) (region.c; docs/rewrite/regionscope/DESIGN.md). E140: never branched to
@ 0x48  b bicat_scope_hook      scope auto level (API 33): Icom's "bl 0x201203b4" (sweep converter) at 0x201204a8
@ 0x4c  b bicat_micscreen_hook  mic listen (API 35): Icom's "bl 0x200f125c" (Voice TX screen test) at 0x20060f10 in the
@                               routing's receive branch (miclisten.c; docs/MIC_PATH.md 7.1)
@
@ Ready gate (docs/incident/HARDENING.md): every hook below first checks bicat_ready == BICAT_READY_MAGIC
@ (bicat_ready.h). Until bicat_runtime_init() has finished, each one runs only Icom's original code path and touches
@ no B-ICAT state. NOT_READY leaves Z set when ready; it uses one scratch register and the flags (6 instructions).
#include "bicat_ready.h"
#include "icom_addr.h"                @ per firmware variant (bicat/bind/<FW>/, gen_bind.py; docs/J140.md)
    .syntax unified
    .arm
    .macro NOT_READY rt
    ldr     \rt, =bicat_ready
    ldr     \rt, [\rt]
    eor     \rt, \rt, #(BICAT_READY_MAGIC & 0xff000000)
    eor     \rt, \rt, #(BICAT_READY_MAGIC & 0x00ff0000)
    eor     \rt, \rt, #(BICAT_READY_MAGIC & 0x0000ff00)
    eors    \rt, \rt, #(BICAT_READY_MAGIC & 0x000000ff)
    .endm
    @ hooks that replace a BL: ip and the flags are free (AAPCS); not ready -> Icom's original callee, as if unpatched
    .macro GATE_BL icom
    NOT_READY ip
    ldrne   pc, =\icom
    .endm
    .section .bicat_entry, "ax"
    .global _bicat_entry
_bicat_entry:
    b       bicat_audio_hook
    .word   bicat_ctl
    .word   0x54414342                  @ 'BCAT'
    .word   BICAT_RT_VERSION            @ runtime version (M4)
    b       bicat_tx_audio_hook
    b       bicat_modsrc_hook
    b       bicat_afgate_hook
    b       bicat_mic_hook
    b       bicat_recstart_hook
    b       bicat_touch_hook
    b       bicat_key_hook
    b       bicat_keyhold_hook
    b       bicat_civ_hook
    b       bicat_dabt_hook
    b       bicat_pabt_hook
    b       bicat_und_hook
    b       bicat_irq_hook
    b       bicat_region_hook
    b       bicat_scope_hook
    b       bicat_micscreen_hook

    .text
@ RX: r1 = 36 mono s16 samples at 48 kHz. Run the producer, then tail-call Icom's original with its arguments.
    .global bicat_audio_hook
bicat_audio_hook:
    push    {r0, r1, r2, r3, r4, lr}
    mov     r0, r1
    bl      bicat_audio_block
    pop     {r0, r1, r2, r3, r4, lr}
    ldr     pc, =ICOM_AUDIO_CALLEE      @ Icom's original callee (ARM)

@ TX: (r0 = int16 dst[36], r1 = enable). While B-ICAT transmits, fill dst from the app's TX ring; otherwise
@ tail-call Icom's own WLAN-audio function unchanged.
    .global bicat_tx_audio_hook
bicat_tx_audio_hook:
    GATE_BL ICOM_TX_WLAN_AUDIO
    push    {r0, r1, r4, lr}
    bl      bicat_tx_fill               @ returns 1 if it filled dst
    cmp     r0, #0
    pop     {r0, r1, r4, lr}
    bxne    lr
    ldr     pc, =ICOM_TX_WLAN_AUDIO     @ Icom's original (ARM)

@ Modulation source lookup: replaces "ldrb r0, [r0, r1]". While B-ICAT transmits, answer 8 (the WLAN audio path,
@ as ICAP does); otherwise do the original load. Uses only r3 and the flags (the same footprint as ICAP's
@ replacement, proven on real radios); lr is the BL's own. Only bicat_tx_active == 1 counts, and only once ready.
    .global bicat_modsrc_hook
bicat_modsrc_hook:
    NOT_READY r3
    ldreq   r3, =bicat_tx_active
    ldreq   r3, [r3]
    cmpeq   r3, #1
    ldrbne  r0, [r0, r1]
    moveq   r0, #8
    bx      lr

@ Microphone: r0 = 36 mono s16 at 48 kHz (FUN_200ffd54's first-word array). Feed B-ICAT, then Icom's original.
    .global bicat_mic_hook
bicat_mic_hook:
    GATE_BL ICOM_MIC_CALLEE
    push    {r0, r1, r2, r3, r4, lr}
    bl      bicat_mic_block
    pop     {r0, r1, r2, r3, r4, lr}
    ldr     pc, =ICOM_MIC_CALLEE

@ QSO recorder start (FUN at 0x200bca6c, a leaf: no bl here). Replaces "mov r3, #1"; r3 = 1 normally, 0 while paused
@ (the routine then rewrites the idle values: nothing starts). Flags are set again by the routine before use.
@ Input (API 9). Touch: FUN_20108634(u16 *x, u16 *y, 0) copies the calibrated touch position (9999 = none) for
@ Icom's GUI. Call it, then let B-ICAT see the position and, while an app holds a full-screen grab, replace it by 9999.
    .global bicat_touch_hook
bicat_touch_hook:
    GATE_BL ICOM_TOUCH_READ
    push    {r0, r1, r4, lr}
    bl      ICOM_TOUCH_READ
    pop     {r0, r1}
    bl      bicat_touch_filter
    pop     {r4, pc}
@ Keys: FUN_2007ef78 / FUN_2007ee08 return non-zero when a key event is ready (code at 0x2038042c+5). While grabbed,
@ B-ICAT takes the code and returns 0 (Icom's dispatcher then does nothing).
    .global bicat_key_hook
bicat_key_hook:
    GATE_BL ICOM_KEY_SCAN
    push    {r4, lr}
    bl      ICOM_KEY_SCAN
    mov     r1, #0
    bl      bicat_key_filter
    pop     {r4, pc}
    .global bicat_keyhold_hook
bicat_keyhold_hook:
    GATE_BL ICOM_KEY_HOLD
    push    {r4, lr}
    bl      ICOM_KEY_HOLD
    mov     r1, #1
    bl      bicat_key_filter
    pop     {r4, pc}

@ CI-V (API 11): B-ICAT's command 0x12 20-2f, else Icom's NG sender with the original arguments
    .global bicat_civ_hook
bicat_civ_hook:
    GATE_BL ICOM_CIV_NG
    push    {r0, r1, r2, r3, r4, lr}
    bl      bicat_civ
    cmp     r0, #0
    pop     {r0, r1, r2, r3, r4, lr}
    bxne    lr
    ldr     pc, =ICOM_CIV_NG

    .global bicat_recstart_hook
bicat_recstart_hook:
    NOT_READY r3
    movne   r3, #1                          @ not ready: Icom's own "mov r3, #1"
    ldrne   pc, =ICOM_RECSTART_RET
    ldr     r3, =bicat_ctl + 0x2c0          @ ctl.icomrec_pause
    ldr     r3, [r3]
    cmp     r3, #0
    moveq   r3, #1
    movne   r3, #0
    ldr     pc, =ICOM_RECSTART_RET

@ Receive-audio gate (DSP word 0x01 bit 11, computed by FUN_2011b5dc): Icom closes it while a voice-player screen
@ is open (byte 0x203e1b30+0x2fc). B-ICAT adds its own reason: ctl.spk_mute (app speech on the speaker, or the
@ app asked for it). Replaces "ldrb r5, [r6, #0x2fc]"; uses only r5 and ip (free there), flags kept (saved around
@ the ready check); the function saved lr in its prologue. Not ready: Icom's load only.
    .global bicat_afgate_hook
bicat_afgate_hook:
    ldrb    r5, [r6, #0x2fc]
    push    {r0, r1}
    mrs     r1, cpsr
    NOT_READY ip
    bne     1f
    ldr     ip, =bicat_ctl + 0x28c          @ ctl.spk_mute, then ctl.spk_gate_calls
    ldr     r0, [ip, #4]
    add     r0, r0, #1
    str     r0, [ip, #4]
    ldr     ip, [ip]
    orr     r5, r5, ip
1:  msr     cpsr_f, r1
    pop     {r0, r1}
    bx      lr
    .ltorg

@ Band plan (705J140): Icom's region function is "mov r0,#0; bx lr" (always Japan); the first word branches here
@ (b, not bl: lr is the caller's). Answer ctl.region (0 jp, 1 us, 2 eu; region.c sets it only after the TX list
@ pointers are in place), 0 until ready or for any other value. The callers keep values in r1-r3 across the call
@ (Ghidra: extraout_r2 / r3): only r0 changes; ip, the flags and the stack are given back.
    .global bicat_region_hook
bicat_region_hook:
    push    {ip}
    mrs     ip, cpsr
    NOT_READY r0
    ldreq   r0, =bicat_ctl
    ldrbeq  r0, [r0, #0x402]            @ ctl.region (bicat_ctl.h)
    movne   r0, #0
    cmp     r0, #2
    movhi   r0, #0
    msr     cpsr_f, ip
    pop     {ip}
    bx      lr

@ Scope sweep converter (API 33): no arguments, no result (Icom's caller overwrites r0). bicat_scope_conv() returns 1
@ when it wrote the 475 display bytes itself (auto level on), else Icom's own converter runs: off = stock exactly.
    .global bicat_scope_hook
bicat_scope_hook:
    GATE_BL ICOM_SCOPE_CONV
    push    {r4, lr}
    bl      bicat_scope_conv
    cmp     r0, #0
    pop     {r4, lr}
    bxne    lr
    ldr     pc, =ICOM_SCOPE_CONV

@ ---- crash isolation (API 19, crash.c) ----
@ Abort / undefined mode, entered from Icom's vector table. Save the scratch registers and the flags, ask
@ bicat_fault_check(kind, lr, spsr, fsr, far). 0: restore everything and continue in Icom's own handler exactly as
@ if B-ICAT were not there. 1: the app faulted - return from the exception into bicat_fault_resume on the app's task.
    .macro FAULT_ENTRY kind, icom, fsr_far
    push    {r0, r1, r2, r3, r12, lr}
    mrs     r12, cpsr
    push    {r12}
    sub     sp, sp, #4                  @ 5th argument slot; keeps the stack 8-byte aligned (8 words)
    mov     r1, lr
    mrs     r2, spsr
    \fsr_far
    str     r12, [sp]
    mov     r0, #\kind
    bl      bicat_fault_check
    add     sp, sp, #4
    pop     {r12}
    cmp     r0, #0
    bne     1f
    msr     cpsr_f, r12                 @ the flags as they were on entry
    pop     {r0, r1, r2, r3, r12, lr}
    ldr     pc, =\icom
1:  pop     {r0, r1, r2, r3, r12, lr}
    b       bicat_fault_return
    .endm

    .global bicat_dabt_hook
bicat_dabt_hook:
    FAULT_ENTRY 0, ICOM_ICOM_DABT, "mrc p15, 0, r3, c5, c0, 0; mrc p15, 0, r12, c6, c0, 0"
    .global bicat_pabt_hook
bicat_pabt_hook:
    FAULT_ENTRY 1, ICOM_ICOM_PABT, "mrc p15, 0, r3, c5, c0, 1; mrc p15, 0, r12, c6, c0, 2"
    .global bicat_und_hook
bicat_und_hook:
    FAULT_ENTRY 2, ICOM_ICOM_UND, "mov r3, #0; mov r12, #0"
    .ltorg

@ back to the faulting mode (User / System) at bicat_fault_resume: ARM state, IRQ / FIQ enabled, IT / J cleared
bicat_fault_return:
    push    {r0}
    mrs     r0, spsr
    bic     r0, r0, #0xff00             @ IT[7:2]
    bic     r0, r0, #0x06000000         @ IT[1:0]
    bic     r0, r0, #0x01000000         @ J
    bic     r0, r0, #0xe0               @ I, F, T
    msr     spsr_fsxc, r0
    pop     {r0}
    ldr     lr, =bicat_fault_resume
    movs    pc, lr

@ on the app's task: a fresh stack at the top of the app's own stack area (the app is finished), then clean up
bicat_fault_resume:
    ldr     r0, =bicat_ctl
    ldr     r1, [r0, #0x29c]            @ app_stack_lo   (crash.c checks the offsets)
    ldr     r2, [r0, #0x2a0]            @ app_stack_size
    add     sp, r1, r2
    bic     sp, sp, #7
    bl      bicat_app_crashed
2:  b       2b
    .ltorg

@ ---- CPU sampler (API 22, stats.c): every IRQ counts the task it interrupted, then Icom's IRQ handler runs unchanged.
@ IRQ mode; only r0-r2 are used and restored, flags restored. Task code runs in User / System mode: anything else
@ (RTX kernel in SVC, another exception) counts as id 0 ("kernel / other").
    .global bicat_irq_hook
bicat_irq_hook:
    push    {r0, r1, r2, r3}
    mrs     r3, cpsr                    @ keep the flags
    NOT_READY r0
    bne     2f                          @ not ready: straight on to Icom's handler
    mrs     r0, spsr
    and     r0, r0, #0x1f
    cmp     r0, #0x10
    cmpne   r0, #0x1f
    movne   r0, #0
    bne     1f
    ldr     r0, =ICOM_RAM_RTX_RUN       @ os_tsk.run: running TCB
    ldr     r0, [r0]
    cmp     r0, #0
    ldrbne  r0, [r0, #3]                @ task id
    cmp     r0, #31
    movhi   r0, #0
1:  ldr     r1, =bicat_irq_cnt          @ uint32_t[33]: per task id, [32] = all
    ldr     r2, [r1, r0, lsl #2]
    add     r2, r2, #1
    str     r2, [r1, r0, lsl #2]
    ldr     r2, [r1, #128]
    add     r2, r2, #1
    str     r2, [r1, #128]
2:  msr     cpsr_f, r3
    pop     {r0, r1, r2, r3}
    ldr     pc, =ICOM_ICOM_IRQ          @ Icom's IRQ handler
    .ltorg

@ API 35 mic listen: r0 = Icom's current screen id. Not ready -> Icom's test as if unpatched. Ready: when mic listen asks
@ for it (bicat_mic_hook_on: listen on, not keyed, VOX off) answer 1 = "a Voice TX screen is open" (Icom then takes the
@ mic in receive); otherwise Icom's own test with the screen id.
    .global bicat_micscreen_hook
bicat_micscreen_hook:
    GATE_BL ICOM_VOICE_SCREEN
    push    {r0, lr}
    bl      bicat_mic_hook_on
    cmp     r0, #0
    pop     {r0, lr}
    movne   r0, #1
    bxne    lr
    ldr     pc, =ICOM_VOICE_SCREEN
    .ltorg
