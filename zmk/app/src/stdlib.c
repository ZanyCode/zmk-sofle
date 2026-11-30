/*
 * Copyright (c) 2022 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include <zmk/stdlib.h>
#include <string.h>

/*
 * ANSI C version of strlcpy
 * Based on the NetBSD strlcpy man page.
 *
 * Nathan Myers <ncm-nospam@cantrip.org>, 2003/06/03
 * Placed in the public domain.
 */

size_t strlcpy(char *dst, const char *src, size_t size) {
    const size_t len = strlen(src);
    if (size != 0) {
        const size_t copied = (len > size - 1) ? size - 1 : len;
        memcpy(dst, src, copied);
        // Terminate after the copy (upstream only wrote dst[size - 1], so a shorter string kept
        // the tail of the longer one before it).
        dst[copied] = 0;
    }
    return len;
}
