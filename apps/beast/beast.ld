/* beast.ld - BillyBEAST's link: apps/common/app.ld plus the NAV overlay (.ovl -> NAV.OVL, apps/beast/beastovl.h).
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * The window is linked at APP_LINK (build.sh: 0x100000) instead of 0; tools/mkapp_own.py --base subtracts it, so the
 * .APP is the same as from app.ld. .ovl is linked at OVL_LINK = APP_LINK - (APP_BASE - OVL_RUN): the distance from the
 * window to the overlay is the one at run time, so the overlay's calls into the window (and the window's table reads)
 * need no relocation. A wrapped negative OVL_LINK with the window at 0 makes ld insert absolute veneers (2026-12-21).
 * APP_LINK and OVL_LINK come from the command line (-Wl,--defsym).
 */
OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_app_entry)

SECTIONS
{
    . = APP_LINK;
    .text : {
        KEEP(*(.text.app_entry))
        *(.text .text.*)
        *(.glue_7 .glue_7t .vfp11_veneer .v4_bx)
    }
    .rodata : ALIGN(4) {
        *(.rodata .rodata.*)
    }
    .data : ALIGN(4) {
        *(.data .data.*)
        . = ALIGN(4);
    }
    __app_image_end = .;
    .bss (NOLOAD) : ALIGN(4) {
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
    }
    __app_bss_end = .;

    .ovl OVL_LINK : {
        KEEP(*(.ovl.head))          /* struct ovl_tab first: magic, build ID, entry pointers */
        *(.ovl .ovl.*)
        . = ALIGN(4);
    }

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
