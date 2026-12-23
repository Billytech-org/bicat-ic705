/* app.ld - link script for a B-ICAT .APP: one image linked at address 0, rebased by the loader.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources (own): bicat/runtime/loader.c (the file's image is copied to the app window as is, every R_ARM_ABS32 word
 * listed in the file gets the load address added, then load_size .. load_size + bss_size is zeroed; entry =
 * image + entry_off), docs/rewrite/glue.md. Link with -Wl,--emit-relocs so tools/mkapp_own.py sees the relocations.
 *
 * Layout: entry stub first (entry_off 0), code, read-only data, initialised data, then bss (not in the file).
 */
OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_app_entry)

SECTIONS
{
    . = 0;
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
        . = ALIGN(8);       /* bss ends on 8: free_lo (mem_info) starts there, AAPCS 8-byte granularity */
    }
    __app_bss_end = .;

    /* no unwinding tables, no notes (constructors are not supported: they would show up as orphan sections) */
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
