#ifndef BICAT_SD_H
#define BICAT_SD_H
#include <stdint.h>
#define SD_E_NOCARD (-1)
#define SD_E_IO     (-2)
#define SD_E_SHORT  (-3)
#define SD_E_FULL   (-4)     /* refused: the write would reach the reserve kept free for Icom's own writers (CARD_FULL.md) */
#define SD_APPS_DIR "C:\\IC-705\\Apps\\"
int  sd_ready(void);
int  sd_create(const char *path, uint32_t *fh);          /* write: create or truncate (folder created if missing) */
int  sd_append(const char *path, uint32_t *fh, uint32_t *size);   /* write at the end; created if missing */
int  sd_dir_list(const char *path, int (*cb)(void *u, const char *name, uint32_t size, uint32_t mtime, uint8_t attr), void *u);
int  sd_write(uint32_t fh, const void *buf, uint32_t len);   /* bytes written or <0 */
int  sd_open(const char *path, uint32_t *fh);
int  sd_seek(uint32_t fh, uint32_t off, uint32_t whence, uint32_t *pos);
int  sd_read(uint32_t fh, void *buf, uint32_t len);
int  sd_read_all(uint32_t fh, void *buf, uint32_t len);
void sd_close(uint32_t fh);
/* card-full protection (docs/CARD_FULL.md): B-ICAT never writes into the last max(4 MiB, 1 %) of the card */
int  sd_room(uint32_t len);          /* 0 = len bytes fit above the reserve (or no figure: other firmware), SD_E_FULL */
void sd_truncate(const char *path);  /* empty a file B-ICAT left half-written (create = truncate, then close)      */
void sd_space_tick(void);            /* B-ICAT task, once a second: Icom's free count refreshed every 30 s         */
#define SD_PATHS ((char (*)[48])0x20830e40u)   /* Tier-0 carve 0x20830e40..0x20830f30: paths of files opened with
                                                  truncate, [0..3] = app handles (svc.c), [4] = recording (rec.c), so a
                                                  half-written file can be emptied. Written before use (open), never
                                                  read for a slot that was not filled (check_ram_rule ALLOW) */
#endif
