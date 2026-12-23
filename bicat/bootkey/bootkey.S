@ SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
@ B-ICAT boot key: hold POWER at a cold power-on to boot the other A/B slot (IC-705, 705E140 stock loader).
@ Design and evidence: docs/rewrite/bootkey/DESIGN.md. Clean-room record: docs/rewrite/bootkey/CLEANROOM_LOG.md.
@ Sources: our own disassembly of the stock loader (build/E140/bootstrap.bin, read-only); Renesas RZ/A1H hardware
@ manual R01UH0403EJ0700 (Table 1.6 balls, ch. 12 WRCSR, ch. 54 ports, ch. 55 DSFR); IC-705 service manual
@ (front unit: S102 [POWER] pulls PWRK to ground, R834 47k pull-up; PWRK = CPU ball U4 = P8_7; PWRDS = ball AB5 =
@ P10_3 drives Q81 / DS81 "Power" LED); ARMv7-A PMU (cycle counter).
@
@ Where it runs. This code sits in free bootstrap flash at 0x18008000 and runs in place (XIP), after the stock loader
@ has set the SPI flash up. The stock loader is changed in exactly two words (bicat/bootkey/bootkey.py, HOOKS):
@   0x18004604  bl 0x200045b4 (the marker compare)  ->  ldr pc, [pc, #0x1ec]   (loads the word at 0x200047f8)
@   0x180047f8  0x00000000 (pad after the tag text) ->  0x18008000             (this entry)
@ The loader still copies 0x9bc bytes to 0x20004000, so retention RAM is used exactly as before.
@
@ Contract with the stock code at 0x20004604 (inside the slot choice 0x200045f4):
@   in:  r0 = 0x18bf0000 (marker), r1 = the tag text at 0x200047e8, r2 = 16; the caller's r4/lr are on the stack.
@   out: jump to 0x20004608 with r0 = 0 -> slot B (0x18600000), r0 != 0 -> slot A (0x18010000). The stock code then
@        loads the slot header, pops {r4, lr} and decompresses. Everything else is as on entry.
@
@ What it does:
@   1. r0 = the stock compare (the slot the marker names).
@   2. Only on a cold power-on: watchdog flag WRCSR.WOVF clear, no deep-standby cancel flag in DSFR, and the wake
@      byte the loader just recorded (0x20004f20) clear. Wakes and watchdog resets return the stock choice here.
@   3. POWER must read down at the first look (a 4096-pass loop after its input buffer is enabled; no timer, so a
@      normal boot never depends on the PMU), and then stay down for HOLD_CYC cycles of the PMU cycle counter
@      (2.5 s at 400 MHz). A release at any point = normal boot. If the counter did not run, the hold simply lasts
@      until POWER is released, and the boot goes on normally.
@   4. The other slot must look bootable (header bounds, end of its stream programmed). Then the choice is inverted.
@   5. Feedback on the Power LED until POWER is released (at most 8 s): fast blink = other slot, slow blink = the
@      other slot is not bootable, booting the marked one. P10_3, PM10_3, PIBC8_7 and the PMU are put back.
@ It never writes flash and never changes the marker: the override lasts for this boot only.

        .syntax unified
        .arm
        .section .text.bootkey, "ax"
        .global bootkey_entry

        .equ STOCK_MEMCMP,  0x200045b4      @ stock loader: compare r2 bytes, r0 = 0 equal / 1 different
        .equ STOCK_RESUME,  0x20004608      @ stock loader: the instruction after the replaced call
        .equ WAKE_BYTE,     0x20004f20      @ stock loader: DSFR.IOKEEP as read at this boot
        .equ WRCSR,         0xfcfe0004      @ watchdog reset control/status (8-bit read), bit 7 WOVF
        .equ DSFR,          0xfcff1808      @ deep standby cancel source flags; bit 15 IOKEEP
        .equ PORT,          0xfcfe3000      @ Pn: P10 at +0x28;  PPRn = +0x200: PPR8 at +0x220;  PMn = +0x300
        .equ PIBC8,         0xfcfe7020      @ port input buffer control 8
        .equ KEY_BIT,       0x80            @ P8_7 = PWRK, low while POWER is pressed
        .equ LED_BIT,       0x08            @ P10_3 = PWRDS, high = Power LED on
        .equ SLOT_A,        0x18010000
        .equ SLOT_B,        0x18600000
        .equ SLOT_P_MAX,    0x5f0000 - 8    @ a slot is 0x5f0000 bytes: 8-byte header + stream
        .equ IMG_MIN,       0x1000
        .equ IMG_MAX,       0x800000        @ 0x20005000 + 8 MiB stays below the loader stack (0x2084b000)
        .equ SETTLE_LOOPS,  4096            @ >= 8192 cycles (>= 20 us at 400 MHz) after enabling the input buffer
        .equ HOLD_CYC,      1000000000      @ 2.5 s at 400 MHz (FRQCR 0x7035 as the stock bootstrap sets it)
        .equ FAST_HALF,     40000000        @ 0.1 s: switching to the other slot
        .equ SLOW_HALF,     200000000       @ 0.5 s: other slot not bootable, staying
        .equ BLINK_MAX,     3200000000      @ 8 s: stop waiting for the release

bootkey_entry:
        push    {r4-r11, lr}
        ldr     r3, =STOCK_MEMCMP
        blx     r3                          @ the stock compare, with the stock arguments
        mov     r4, r0                      @ r4: the stock choice (0 = slot B)

        @ --- 2. cold power-on only ---
        ldr     r1, =WRCSR
        ldrb    r0, [r1]
        tst     r0, #0x80                   @ WOVF: this reset came from the watchdog
        bne     done
        ldr     r1, =DSFR
        ldrh    r0, [r1]
        lsls    r0, r0, #17                 @ flags 14..0 (the loader has already cleared IOKEEP)
        bne     done
        ldr     r1, =WAKE_BYTE
        ldrb    r0, [r1]
        cmp     r0, #0
        bne     done

        @ --- 3. POWER down at the first look, and held ---
        ldr     r5, =PORT
        add     r10, r5, #0x200             @ r10: PPR base
        add     r11, r5, #0x300             @ r11: PM base
        ldr     r1, =PIBC8
        ldrh    r6, [r1]                    @ r6: PIBC8 on entry
        orr     r0, r6, #KEY_BIT
        strh    r0, [r1]                    @ input buffer of P8_7 on (as the stock wake branch does)
        mov     r0, #SETTLE_LOOPS           @ a plain loop, no timer: a normal boot never depends on the PMU
settle: subs    r0, r0, #1
        bne     settle
        ldrh    r0, [r10, #0x20]            @ PPR8
        tst     r0, #KEY_BIT
        bne     unbuf                       @ POWER not down: normal boot (PMU never touched)
        mrc     p15, 0, r7, c9, c12, 0      @ r7: PMCR on entry
        mrc     p15, 0, r8, c9, c12, 1      @ r8: PMCNTENSET on entry
        bic     r0, r7, #0x28               @ DP = 0, D = 0: count every cycle
        orr     r0, r0, #1                  @ E = 1
        mcr     p15, 0, r0, c9, c12, 0
        mov     r0, #0x80000000
        mcr     p15, 0, r0, c9, c12, 1      @ cycle counter on
        isb
        mrc     p15, 0, r9, c9, c13, 0      @ r9: start of the hold
hold:   ldrh    r0, [r10, #0x20]            @ PPR8
        tst     r0, #KEY_BIT
        bne     restore                     @ released before the hold time: normal boot
        mrc     p15, 0, r0, c9, c13, 0
        sub     r0, r0, r9
        ldr     r1, =HOLD_CYC
        cmp     r0, r1
        blo     hold

        @ --- 4. the other slot must look bootable ---
        cmp     r4, #0
        ldreq   r0, =SLOT_A                 @ marker names B: the other slot is A
        ldrne   r0, =SLOT_B
        bl      slot_sane
        cmp     r0, #0
        ldreq   r9, =SLOW_HALF
        beq     feedback
        ldr     r9, =FAST_HALF
        cmp     r4, #0
        moveq   r4, #1                      @ B -> A
        movne   r4, #0                      @ A -> B

        @ --- 5. Power LED until POWER is released ---
feedback:
        ldrh    r0, [r5, #0x28]             @ P10
        ldrh    r1, [r11, #0x28]            @ PM10
        push    {r0, r1}
        bic     r1, r1, #LED_BIT
        strh    r1, [r11, #0x28]            @ P10_3 output
        mrc     p15, 0, r2, c9, c13, 0      @ r2: start of the feedback
        mov     r3, r2                      @ r3: last toggle
toggle: ldrh    r0, [r5, #0x28]
        eor     r0, r0, #LED_BIT
        strh    r0, [r5, #0x28]
wait:   ldrh    r0, [r10, #0x20]
        tst     r0, #KEY_BIT
        bne     unlit                       @ released
        mrc     p15, 0, r0, c9, c13, 0
        sub     r1, r0, r2
        ldr     r12, =BLINK_MAX
        cmp     r1, r12
        bhs     unlit                       @ still held after 8 s: go on anyway
        sub     r1, r0, r3
        cmp     r1, r9
        blo     wait
        mov     r3, r0
        b       toggle
unlit:  pop     {r0, r1}                    @ P10 and PM10 on entry
        and     r0, r0, #LED_BIT
        ldrh    r12, [r5, #0x28]
        bic     r12, r12, #LED_BIT
        orr     r12, r12, r0
        strh    r12, [r5, #0x28]
        and     r1, r1, #LED_BIT
        ldrh    r12, [r11, #0x28]
        bic     r12, r12, #LED_BIT
        orr     r12, r12, r1
        strh    r12, [r11, #0x28]

restore:
        tst     r8, #0x80000000
        moveq   r0, #0x80000000
        mcreq   p15, 0, r0, c9, c12, 2      @ PMCNTENCLR: cycle counter off again if it was off
        mcr     p15, 0, r7, c9, c12, 0      @ PMCR as on entry
unbuf:  ldr     r1, =PIBC8
        strh    r6, [r1]                    @ PIBC8 as on entry
done:   mov     r0, r4
        pop     {r4-r11, lr}
        ldr     pc, =STOCK_RESUME

@ r0 = slot base -> r0 = 1 if the slot looks bootable, else 0. Uses r1-r3, r12 only. Frozen limits, no
@ release-specific value: P (packed length) in [IMG_MIN, SLOT_P_MAX], U (image length) in [IMG_MIN, IMG_MAX], and
@ the last 32 bytes of the stream not all 0xFF (Icom's updater writes a slot from its start, so a programmed end
@ means the whole stream was written).
slot_sane:
        ldr     r1, [r0]
        ldr     r2, [r0, #4]
        cmp     r1, #IMG_MIN
        blo     insane
        ldr     r3, =SLOT_P_MAX
        cmp     r1, r3
        bhi     insane
        cmp     r2, #IMG_MIN
        blo     insane
        cmp     r2, #IMG_MAX
        bhi     insane
        add     r3, r0, #8
        add     r3, r3, r1
        sub     r3, r3, #32
        mov     r12, #0xff
        mov     r2, #32
tail:   ldrb    r1, [r3], #1
        and     r12, r12, r1
        subs    r2, r2, #1
        bne     tail
        cmp     r12, #0xff
        beq     insane
        mov     r0, #1
        bx      lr
insane: mov     r0, #0
        bx      lr

        .ltorg
