/* SPDX-License-Identifier: MIT  (c) 2026 Hellbilly project
 * nixie_utcoff.c - NIXIE's utcoff= parser (apps/nixie/nxcfg.h nx_utcoff, as nixie.c utc_off calls it) on the PC.
 *   nixie_utcoff VALUE ...     prints "VALUE=1 MINUTES" for a value the map takes, "VALUE=0" for one it refuses (0 used) */
#include <stdio.h>
#include "../../../apps/nixie/nxcfg.h"

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) { int m = 0; if (nx_utcoff(argv[i], &m)) printf("%s=1 %d\n", argv[i], m); else printf("%s=0\n", argv[i]); }
    return 0;
}
