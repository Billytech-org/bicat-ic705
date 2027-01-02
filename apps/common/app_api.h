/* app_api.h - the B-ICAT app binary interface: .APP file header, service table, app-side call wrappers.
 *
 * SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Sources (own code only): the loader that reads the header (bicat/runtime/loader.c, mod.c, digi.c), the service
 * table the runtime hands every app (bicat/runtime/svc.c, its designated initialisers and function signatures), the
 * B-ICAT extensions (bicat/sdk/bicat.h), docs/BICAT.md, docs/APP_RULES.md. Field order, offsets and the numeric codes
 * were measured on the runtime as built (bicat.elf: the table's words against svc.c's function symbols; loader.o /
 * svc.o: header offsets, struct stores, error returns). Written for docs/rewrite/glue.md without opening icap.h.
 *
 * Credit: the interface itself is ICAP, designed by Dawid SQ6EMM (icap-sdk, MIT, Copyright (c) 2026 Dawid SQ6EMM): the
 * .APP format, the service table, the names and the one-line wrappers. B-ICAT began on his ICAP. 23 lines here equal
 * lines of his icap.h, most of them wrappers and constants the interface itself fixes. His notice covers those parts:
 * third_party/icap-sdk-LICENSE.txt in the public repository.
 *
 * The identifiers (struct icap_svc, ICAP_E_*, icap_open, ...) are the names the runtime and the apps already use for
 * this interface (ICAP ABI 3 compatible, so ICAP apps keep running and our apps still run on ICAP). Only the layout
 * matters to the loader; every offset below is checked by a static assertion against the measured value.
 *
 * Use: an app includes this header (or bicat.h built with -DBICAT_OWN_API), links apps/common/app_start.S first with
 * apps/common/app.ld, and is packed by tools/mkapp_own.py. app_main(svc) calls icap_use(svc) before anything else.
 */
#ifndef APP_API_H
#define APP_API_H

#include <stdint.h>
#include <stddef.h>

/* ---- versions, identities ---- */
#define ICAP_ABI_VERSION   3u            /* service table generation the runtime offers (svc.c abi_version)       */
#define ICAP_RADIO_IC705   0x705u        /* radio_id in the table                                                  */
#define ICAP_MODEL_IC705   0x1u          /* header models bit 0: built for the IC-705 (the loader refuses others)  */

/* ---- .APP file header (64 bytes, little-endian; loader.c load()) ----
 * File = header [+ 32-byte extension] + image (load_size bytes, linked at 0) + reloc_count u32 image offsets.
 * crc32 = CRC-32 (IEEE, reflected 0xEDB88320, init/final ~0) over image then relocation table. */
#define ICAP_MAGIC         0x50414349u   /* "ICAP" as a little-endian u32                                         */
#define ICAP_HDR_SIZE      64u
#define ICAP_HDR_SIZE_EXT  96u           /* header + 32-byte extension: ext[0..4] = decoder mode name (digi.c)    */
#define ICAP_FLAG_SPLIT    0x1u          /* two-segment image: refused by B-ICAT                                  */
#define ICAP_FLAG_MODULE   0x80000000u   /* code module (.MOD, mod.c): the app loader refuses it                  */
#define ICAP_FLAG_CAPS     0x0000ff00u   /* B-ICAT API 31: capability bits (bicat.h BICAT_CAP_*; tune = 0x100)    */
struct icap_header {
    uint32_t magic;          /*  0 ICAP_MAGIC                                                                     */
    uint16_t abi_version;    /*  4 the table generation the app needs (<= 3)                                     */
    uint16_t hdr_size;       /*  6 ICAP_HDR_SIZE or ICAP_HDR_SIZE_EXT                                             */
    uint32_t models;         /*  8 ICAP_MODEL_* bits                                                              */
    uint32_t rsv0;           /* 12 0                                                                              */
    uint32_t load_size;      /* 16 image bytes in the file (multiple of 4)                                       */
    uint32_t bss_size;       /* 20 zeroed bytes after the image                                                   */
    uint32_t entry_off;      /* 24 entry point, image offset                                                      */
    uint32_t reloc_count;    /* 28 words to rebase (R_ARM_ABS32: word += load address)                            */
    uint32_t stack_size;     /* 32 bytes; <= 16 KB: the classic stack, <= 64 KB: carved from the heap top          */
    uint32_t crc32;          /* 36 image + relocation table                                                       */
    char     name[16];       /* 40 shown name, NUL-terminated (15 characters used)                                */
    uint32_t flags;          /* 56 ICAP_FLAG_*                                                                     */
    uint32_t rsv1;           /* 60 B-ICAT API 35: bits 0-15 the app's own TX limit in s (mkapp_own.py --txmax; 0 none) */
};

/* ---- return codes (negative = error) ---- */
#define ICAP_E_ARG       (-1)            /* bad argument                                                          */
#define ICAP_E_NOFD      (-2)            /* no free file handle (4 per app)                                       */
#define ICAP_E_IO        (-3)            /* card / file-system error                                              */
#define ICAP_E_NAME      (-4)            /* bad file name or path                                                 */
#define ICAP_E_PERM      (-5)            /* not allowed (now, or for this app)                                    */
#define ICAP_E_NOSYS     (-6)            /* not offered by this runtime                                           */
#define ICAP_E_OVERRUN   (-7)            /* audio ring overran: samples were lost, reading resumes at the newest  */
#define ICAP_E_BUSY      (-8)            /* try again later                                                       */
#define ICAP_E_NONET     (-9)            /* no network                                                            */
#define ICAP_E_DNS       (-10)           /* host name could not be resolved (net_open)                            */
#define ICAP_E_CONN      (-11)           /* connect failed, connection lost, any other driver error (net_*);
                                            a peer that closed is net_recv's 0, not this code                    */
#define ICAP_E_TIMEOUT   (-12)           /* no progress within the timeout (net_open, net_send); net_recv:
                                            nothing arrived within the timeout (0 ms = one poll)                 */
#define ICAP_E_FULL      (-13)           /* B-ICAT API 30: SD card full - the write / new file would reach the reserve
                                            kept free for the radio's own writers; nothing was written (CARD_FULL.md) */
#define ICAP_E_INUSE     (-14)           /* B-ICAT API 34: net_listen: the port is already in use                 */

/* ---- net_open flags ---- */
#define ICAP_NET_UDP     0x4             /* B-ICAT API 34: UDP datagram socket to host:port (one send = one datagram,
                                            <= 1400 B; datagrams from any other address are dropped)              */

/* ---- f_open modes (low nibble), B-ICAT flags above it (bicat.h BICAT_O_APPEND) ---- */
#define ICAP_O_READ      0
#define ICAP_O_WRITE     1               /* create or truncate                                                    */

/* ---- structures the table's calls fill ---- */
struct icap_meminfo {                    /* mem_info: the app's address window                                    */
    uint32_t app_base, app_limit;        /* window                                                                */
    uint32_t image_end, bss_end;         /* image and bss as loaded                                               */
    uint32_t stack_lo, stack_hi;         /* the app task's stack                                                  */
    uint32_t free_lo, free_hi;           /* unused part of the window, the app's to use                           */
};
struct icap_radio {                      /* radio_state                                                           */
    uint32_t freq_hz;                    /* operating frequency (VFO), Hz                                         */
    uint32_t sub_freq_hz;                /* 0 on the IC-705                                                       */
    uint8_t  mode;                       /* Icom's mode byte: mode << 4 | data bit                                */
    uint8_t  is_tx;                      /* 1 while transmitting                                                  */
    uint8_t  reserved[2];                /* B-ICAT: [0] = BICAT_RS_* (what keys the radio), [1] = 0               */
};
struct icap_time {                       /* clock_now: the radio's clock                                          */
    uint16_t year;
    uint8_t  mon, day, hour, min, sec;   /* 1-12, 1-31, 0-23, 0-59, 0-59                                         */
    uint8_t  wday;                       /* 0 = Sunday                                                            */
};

/* ---- the service table (r0 at the app's entry). All entries 32-bit; 144 bytes, B-ICAT's extensions follow. ---- */
struct icap_svc {
    uint32_t abi_version;                                        /*   0 ICAP_ABI_VERSION                          */
    uint32_t radio_id;                                           /*   4 ICAP_RADIO_IC705                          */
    uint32_t fw_build;                                           /*   8 firmware build (0x705E140)                */
    uint32_t size;                                               /*  12 bytes of the whole table (extensions too) */
    /* console text */
    void     (*print)(const char *s);                            /*  16 next line, scrolls                        */
    void     (*set_line)(int line, const char *s);               /*  20                                           */
    void     (*clear)(void);                                     /*  24                                           */
    /* files in \IC-705\Apps (4 handles) */
    int      (*f_open)(const char *name, int mode);              /*  28 handle or <0                              */
    int      (*f_read)(int fd, void *buf, uint32_t len);         /*  32 bytes or <0                               */
    int      (*f_write)(int fd, const void *buf, uint32_t len);  /*  36 bytes or <0                               */
    int      (*f_close)(int fd);                                 /*  40                                           */
    /* time and the task */
    void     (*sleep_ms)(uint32_t ms);                           /*  44                                           */
    void     (*yield)(void);                                     /*  48                                           */
    uint32_t (*tick_ms)(void);                                   /*  52 ms counter                                */
    int      (*mem_info)(struct icap_meminfo *mi);               /*  56                                           */
    int      (*radio_state)(struct icap_radio *rs);              /*  60                                           */
    int      (*should_stop)(void);                               /*  64 1 = the runtime asks the app to return    */
    uint32_t (*task_id)(void);                                   /*  68                                           */
    uint32_t heap_base;                                          /*  72 the app heap                              */
    uint32_t heap_size;                                          /*  76                                           */
    int      (*clock_now)(struct icap_time *t);                  /*  80                                           */
    /* receive audio, 16-bit mono, 8 kHz unless changed (bicat_audio_set_rate) */
    int      (*audio_read)(int16_t *buf, int nsamp);             /*  84 samples (0 = none yet) or <0              */
    int      (*audio_rate)(void);                                /*  88 Hz                                        */
    void     (*decode_out)(const char *s);                       /*  92 a decoded line: console + B-ICAT's log    */
    /* transmit */
    int      (*tx_begin)(void);                                  /*  96                                           */
    int      (*tx_audio_write)(const int16_t *buf, int nsamp);   /* 100 samples taken or <0                       */
    void     (*tx_end)(void);                                    /* 104                                           */
    /* network (bicat/runtime/net.c: TCP, 2 sockets per app, API 34 UDP + bicat_net_listen; ICAP_E_NOSYS when the NET bind group did not verify) */
    int      (*net_status)(void);                                /* 108                                           */
    int      (*net_open)(const char *host, uint32_t port, uint32_t flags, uint32_t timeout_ms);   /* 112        */
    int      (*net_send)(int h, const void *buf, uint32_t len, uint32_t timeout_ms);              /* 116        */
    int      (*net_recv)(int h, void *buf, uint32_t len, uint32_t timeout_ms);                    /* 120        */
    int      (*net_close)(int h);                                /* 124                                           */
    int      (*net_error)(void);                                 /* 128                                           */
    /* misc */
    int      (*popup)(const char *text);                         /* 132                                           */
    int      (*remove)(const char *name, int flags);             /* 136                                           */
    int      (*mode)(char *buf, int max);                        /* 140                                           */
};

/* the measured layout (bicat.elf table words, loader.o / svc.o offsets): a change here breaks every .APP */
#define APP_API__AT(t, f, o) _Static_assert(offsetof(struct t, f) == (o), #t "." #f " must sit at " #o)
APP_API__AT(icap_header, abi_version, 4);  APP_API__AT(icap_header, hdr_size, 6);   APP_API__AT(icap_header, models, 8);
APP_API__AT(icap_header, load_size, 16);   APP_API__AT(icap_header, bss_size, 20);  APP_API__AT(icap_header, entry_off, 24);
APP_API__AT(icap_header, reloc_count, 28); APP_API__AT(icap_header, stack_size, 32); APP_API__AT(icap_header, crc32, 36);
APP_API__AT(icap_header, name, 40);        APP_API__AT(icap_header, flags, 56);
_Static_assert(sizeof(struct icap_header) == ICAP_HDR_SIZE, "icap_header is 64 bytes");
APP_API__AT(icap_meminfo, image_end, 8);   APP_API__AT(icap_meminfo, stack_lo, 16); APP_API__AT(icap_meminfo, free_hi, 28);
APP_API__AT(icap_radio, mode, 8);          APP_API__AT(icap_radio, is_tx, 9);       APP_API__AT(icap_radio, reserved, 10);
APP_API__AT(icap_time, mon, 2);            APP_API__AT(icap_time, sec, 6);          APP_API__AT(icap_time, wday, 7);
APP_API__AT(icap_svc, print, 16);          APP_API__AT(icap_svc, f_open, 28);       APP_API__AT(icap_svc, tick_ms, 52);
APP_API__AT(icap_svc, heap_base, 72);      APP_API__AT(icap_svc, clock_now, 80);    APP_API__AT(icap_svc, decode_out, 92);
APP_API__AT(icap_svc, tx_begin, 96);       APP_API__AT(icap_svc, net_status, 108);  APP_API__AT(icap_svc, popup, 132);
APP_API__AT(icap_svc, mode, 140);
_Static_assert(sizeof(struct icap_svc) == 144, "the B-ICAT extensions start at byte 144");

/* ---- app side: the table pointer and one-line wrappers ----
 * icap__svc is a weak zero-initialised definition: every file that includes this header may define it, the linker
 * keeps one (no -fcommon needed, no separate .c file). The runtime gets the same 4-byte object it always carried. */
__attribute__((weak)) const struct icap_svc *icap__svc;

static inline void icap_use(const struct icap_svc *s) { icap__svc = s; }

static inline void icap_print(const char *s) { icap__svc->print(s); }
static inline void icap_set_line(int line, const char *s) { icap__svc->set_line(line, s); }
static inline void icap_clear(void) { icap__svc->clear(); }

static inline int icap_open(const char *name, int mode) { return icap__svc->f_open(name, mode); }
static inline int icap_read(int fd, void *buf, uint32_t len) { return icap__svc->f_read(fd, buf, len); }
static inline int icap_write(int fd, const void *buf, uint32_t len) { return icap__svc->f_write(fd, buf, len); }
static inline int icap_close(int fd) { return icap__svc->f_close(fd); }

static inline void icap_sleep_ms(uint32_t ms) { icap__svc->sleep_ms(ms); }
static inline void icap_yield(void) { icap__svc->yield(); }
static inline uint32_t icap_ticks(void) { return icap__svc->tick_ms(); }
static inline int icap_mem_info(struct icap_meminfo *mi) { return icap__svc->mem_info(mi); }
static inline int icap_radio_state(struct icap_radio *rs) { return icap__svc->radio_state(rs); }
static inline int icap_should_stop(void) { return icap__svc->should_stop(); }
static inline uint32_t icap_task_id(void) { return icap__svc->task_id(); }
static inline void *icap_heap(void) { return (void *)(uintptr_t)icap__svc->heap_base; }
static inline uint32_t icap_heap_size(void) { return icap__svc->heap_size; }
static inline int icap_clock_now(struct icap_time *t) { return icap__svc->clock_now(t); }

static inline int icap_audio_read(int16_t *buf, int nsamp) { return icap__svc->audio_read(buf, nsamp); }
static inline int icap_audio_rate(void) { return icap__svc->audio_rate(); }
static inline void icap_decode_out(const char *s) { icap__svc->decode_out(s); }

static inline int icap_tx_begin(void) { return icap__svc->tx_begin(); }
static inline int icap_tx_write(const int16_t *buf, int nsamp) { return icap__svc->tx_audio_write(buf, nsamp); }
static inline void icap_tx_end(void) { icap__svc->tx_end(); }

static inline int icap_net_status(void) { return icap__svc->net_status(); }
static inline int icap_net_open(const char *host, uint32_t port, uint32_t flags, uint32_t timeout_ms) { return icap__svc->net_open(host, port, flags, timeout_ms); }
static inline int icap_net_send(int h, const void *buf, uint32_t len, uint32_t timeout_ms) { return icap__svc->net_send(h, buf, len, timeout_ms); }
static inline int icap_net_recv(int h, void *buf, uint32_t len, uint32_t timeout_ms) { return icap__svc->net_recv(h, buf, len, timeout_ms); }
static inline int icap_net_close(int h) { return icap__svc->net_close(h); }
static inline int icap_net_error(void) { return icap__svc->net_error(); }
static inline int icap_popup(const char *text) { return icap__svc->popup(text); }
static inline int icap_remove(const char *name, int flags) { return icap__svc->remove(name, flags); }

#endif /* APP_API_H */
