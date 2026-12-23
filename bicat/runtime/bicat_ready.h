/* B-ICAT ready word (docs/incident/HARDENING.md). Shared by hook.S and the C files: plain #defines only.
 *
 * bicat_ready lives in .bss, so it is 0 in the flashed image AND cleared by Icom's start-up table (the entry
 * tools/make_image_own.py adds for B-ICAT's .bss) before any interrupt runs. bicat_runtime_init() (audio.c) writes
 * BICAT_READY_MAGIC as its LAST store, from the first receive-audio block. Every hook does nothing (Icom's own path
 * only) unless the word equals the magic: garbage RAM, a half-finished init or a warm restart can never reach
 * B-ICAT state from an interrupt, the 250 us tick or a task hook. */
#ifndef BICAT_READY_H
#define BICAT_READY_H
#define BICAT_RT_VERSION   4                                  /* entry block +0x0c (hook.S)                        */
#define BICAT_READY_MAGIC  (0xB1CA7000 | BICAT_RT_VERSION)
#endif
