/* mod.ld - link script for a B-ICAT code module (.MOD): one image linked at address 0, rebased by mod.c.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources (own): bicat/runtime/mod.c (x_mod_load copies the image to the module region 0x20870000 as is, applies the
 * typed relocation list - ABS32 words, ARM / Thumb MOVT; MOVW stays because the base is 64 KB-aligned - zeroes
 * load_size .. load_size + bss_size and returns image + entry_off as the module's export table; nothing is called),
 * LESSONS_LEARNED.md 2026-11-25 (absolute linker veneers are not relocated), docs/rewrite/mkmod.md.
 *
 * A module has no start code: its ELF entry is a data object, the export table (function pointers, versions, sizes)
 * the app reads after bicat_mod_load(). Define it once, e.g.
 *     const struct my_exports mod_exports __attribute__((section(".rodata.mod_exports"), used)) = { ... };
 * (another name: -Wl,--entry=NAME). It is placed first in .rodata.
 *
 * Link: -nostdlib -T apps/common/mod.ld -Wl,--emit-relocs -Wl,--pic-veneer [-lgcc], compile -fno-pic.
 * -mword-relocations is not needed (MOVW/MOVT absolute pairs are rebased by mod.c), but does no harm.
 * Pack: tools/mkmod_own.py module.elf NAME.MOD --name NAME
 */
OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(mod_exports)

SECTIONS
{
    . = 0;
    .text : {
        *(.text .text.*)
        *(.glue_7 .glue_7t .vfp11_veneer .v4_bx)
    }
    .rodata : ALIGN(4) {
        KEEP(*(.rodata.mod_exports))
        *(.rodata .rodata.*)
    }
    .data : ALIGN(4) {
        *(.data .data.*)
        . = ALIGN(4);
    }
    __mod_image_end = .;
    .bss (NOLOAD) : ALIGN(4) {
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);       /* bss ends on 8 (mod.c hands out the region after it from the next 64-byte line) */
    }
    __mod_bss_end = .;

    /* no unwinding tables, no notes; constructors are not run by mod.c (they would show up as orphan sections) */
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
