/* SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
 * Algorithm sources: none (byte loops). memcpy / memset for freestanding apps: the compiler emits calls to them for
 * struct copies and initialisers. Include in exactly one translation unit of an app (build with
 * -fno-tree-loop-distribute-patterns so these loops are not turned back into calls to themselves). */
#ifndef FTX_MEM_H
#define FTX_MEM_H
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n);
void *memset(void *d, int c, __SIZE_TYPE__ n);
void *memmove(void *d, const void *s, __SIZE_TYPE__ n);
__attribute__((used)) void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
__attribute__((used)) void *memset(void *d, int c, __SIZE_TYPE__ n) { unsigned char *a = d; while (n--) *a++ = (unsigned char)c; return d; }
__attribute__((used)) void *memmove(void *d, const void *s, __SIZE_TYPE__ n)
{
    unsigned char *a = d; const unsigned char *b = s;
    if (a < b) while (n--) *a++ = *b++; else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
#endif
