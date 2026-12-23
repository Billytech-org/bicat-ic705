/* app_start.S - entry of every B-ICAT .APP (placed at image offset 0 by apps/common/app.ld).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources (own): bicat/runtime/loader.c (app_trampoline calls the entry as void (*)(const void *svc) in a fresh RTX
 * task and ends the app when it returns), LESSONS_LEARNED.md 2026-11-25 (RTX starts a task with the FPU off; Icom's
 * undefined-instruction handler enables VFP lazily for a VFP instruction, but a NEON instruction first hangs) and
 * 2026-11-30 (an ARM branch to a Thumb app_main makes the linker add an unrelocated veneer), docs/rewrite/glue.md.
 *
 * On entry: r0 = the service table, lr = the loader's return, sp = the app task's stack, bss already zeroed and the
 * image relocated by the loader. The first instruction is a VFP register read, so the FPU is on before any compiled
 * code can use VFP or NEON; then a tail branch hands r0 and lr to app_main(const struct icap_svc *) unchanged.
 * app_main must be ARM code (build.sh / mkapp_own.py refuse linker veneers).
 */
    .syntax unified
    .arm
    .section .text.app_entry, "ax", %progbits
    .global _app_entry
    .type   _app_entry, %function
_app_entry:
    vmrs    r1, fpscr               @ VFP access: traps once, the firmware turns the FPU on for this task
    b       app_main                @ r0 = svc, returns straight to the loader
    .size   _app_entry, . - _app_entry
