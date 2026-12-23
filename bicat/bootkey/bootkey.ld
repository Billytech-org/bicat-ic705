/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
   B-ICAT boot key: runs in place from free bootstrap flash at 0x18008000 (bootstrap offset 0x8000). */
ENTRY(bootkey_entry)
SECTIONS
{
    . = 0x18008000;
    .text : { *(.text.bootkey) *(.text*) }
    /DISCARD/ : { *(.data*) *(.bss*) *(.ARM.attributes) *(.comment) }
}
