/* B-ICAT runtime: placed in the RAM gap after Icom's 705E140 image (0x20369ddc) and below Icom's RAM variables
 * (0x20380000). The block is part of the patched main image. .bss must be IN the blob as zeros (build.sh objcopy
 * --set-section-flags): Icom's startup never clears this gap (the unpublished incident analysis). */
MEMORY { GAP (rwx) : ORIGIN = 0x2036a000, LENGTH = 0x15c00 }   /* up to 0x2037fc00, keep 1 KB below 0x20380000 */
SECTIONS {
  .text : { KEEP(*(.bicat_entry)) . = ALIGN(64); KEEP(*(.bicat_ctl)) *(.text*) *(.rodata*) } > GAP   /* ctl pinned at 0x2036a080 (the entry block is 68 B), 0x428 B since the NET fields */
  .data : { *(.data*) } > GAP
  .bss  : { __bss_start__ = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } > GAP
  /DISCARD/ : { *(.ARM.exidx*) *(.comment) }
}
