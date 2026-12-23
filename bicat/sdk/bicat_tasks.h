/* Names of Icom's RTX tasks on firmware E 1.40 (B-ICAT runs only on E140), for SYSMON's screen and SYSMON.CSV.
 * RTX gives a task no name: the task id is its creation order, the same on every boot (table os_active_TCB at
 * 0x204b9f30, entry function at TCB + 0x30). Identified 2026-12-03 from each entry's code and the strings it uses
 * (Ghidra, objdump; docs/SYSMON.md "Task names"). B-ICAT's own task, the app's task and idle are named at run time.
 * Unidentified tasks stay "t<N>" rather than a guess. SPDX-License-Identifier: MIT */
#ifndef BICAT_TASKS_H
#define BICAT_TASKS_H
#include <stdint.h>

#define BICAT_TASK_NAMES_N 27
/* 8 characters at most (SYSMON's bars) */
static const char *const bicat_task_names_e140[BICAT_TASK_NAMES_N] = {
    "idle",     /*  0 idle (RTX os_idle_demon)                                                            */
    "rtx-tmr",  /*  1 entry in the RTX kernel code (0x202d4b48), 800 B stack, high priority: timer thread  */
    "main",     /*  2 settings / clone / FS control ("FS_CTL", "IcomCloneFormat3", "PartialVFO"): ~22 % */
    0, 0,       /*  3, 4 one tiny shared loop (0x20243edc), not identified                                */
    "gui",      /*  5 display: EGL / NCGSYS graphics (eglCreateContext ...), glyph table                    */
    "png",      /*  6 libpng 1.6.12 (screen capture / pictures)                                            */
    0,          /*  7                                                                                      */
    "dstar",    /*  8 D-STAR / DV ("CQCQCQ"): ~4 %                                                         */
    "gps",      /*  9 position format "--.--.---"                                                          */
    0,          /* 10                                                                                      */
    "picture",  /* 11 "C:\IC-705\Picture"                                                                   */
    0,          /* 12 twin of 11 (same priority / stack), not identified                                   */
    "dial",     /* 13 MTU2 phase counting + GPIO, 512 B stack, very high priority (encoders)               */
    0,          /* 14                                                                                      */
    "fs-task",  /* 15 beside the FS request API (fs_* 0x201f2450..): file-system request task              */
    "grp-fs",   /* 16 "GRP_FS: no task environment": the GR-FS file system                                 */
    "flash",    /* 17 SPIBSC (serial flash), PNG, "TX Picture History"                                      */
    "voicrec",  /* 18 "IC-705 Voice Recorder Data" (.wav)                                                   */
    0,          /* 19                                                                                      */
    "voice-tx", /* 20 "C:\IC-705\VoiceTx\voicetx1.wav"                                                      */
    0,          /* 21                                                                                      */
    "declog",   /* 22 "IC-705 RTTY Decode" / "PSK Decode" HTML logs                                         */
    "sd-files", /* 23 SD folder list (QsoLog, RxLog, Csv ...), "TX Picture History"                        */
    0, 0, 0     /* 24 (B-ICAT on a normal boot), 25, 26                                                    */
};

/* name of RTX task id for SYSMON: B-ICAT / app / idle from the statistics block, then the E140 table, else 0 */
static inline const char *bicat_task_name(uint32_t id, uint32_t idle_id, uint32_t bicat_id, uint32_t app_id)
{
    if (id == idle_id) return "idle";
    if (bicat_id && id == bicat_id) return "B-ICAT";
    if (app_id && id == app_id) return "app";
    if (id == 0) return "kernel";
    return id < BICAT_TASK_NAMES_N ? bicat_task_names_e140[id] : 0;
}
#endif
