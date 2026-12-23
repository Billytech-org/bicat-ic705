/* gfx_shared.c - link this instead of gfx.c: forwards the gfx_* calls to B-ICAT's copy (API 26, gfx_shared.h); the app
 * saves ~7.5 KB of code and fonts. Needs firmware with API 26 (apps and firmware come from the same release).
 * SPDX-License-Identifier: MIT */
#include "gfx_shared.h"
