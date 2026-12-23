# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md section 6 (6.1 format, 6.2 decoding, 6.3 normative encoder rules);
# stream layout as published by H. Okumura, LZSS.C (1989, public domain), with a 0x00-filled window (SPEC 6.2).
"""LZSS of the main image: 4096-byte window, write position from 0xFEE, groups of 8 items, bit = 1 literal."""

WINDOW = 4096
START = 0xFEE          # 4096 - 18
MIN_MATCH = 3
MAX_MATCH = 18
MAX_DIST = 4095
MAX_CAND = 256


class StreamError(ValueError):
    pass


def decode(stream, image_len, limit=None):
    """Decode image_len bytes (SPEC 6.2). Returns (image, stream bytes used).

    Window positions are mapped onto the output itself: the byte at window position q, read when k image bytes
    have been produced, is output[k - d] with d = (0xFEE + k - q) mod 4096 in 1..4096; a negative index is a
    window byte never written, i.e. 0x00."""
    if limit is None:
        limit = len(stream)
    limit = min(limit, len(stream))
    out = bytearray()
    pos = 0
    k = 0
    U = image_len
    while k < U:
        if pos >= limit:
            raise StreamError('stream ends after %d bytes, %d of %d image bytes produced' % (pos, k, U))
        ctrl = stream[pos]
        pos += 1
        for bit in range(8):
            if k >= U:
                break
            if (ctrl >> bit) & 1:
                if pos >= limit:
                    raise StreamError('stream ends inside a literal at %d' % pos)
                out.append(stream[pos])
                pos += 1
                k += 1
            else:
                if pos + 2 > limit:
                    raise StreamError('stream ends inside a reference at %d' % pos)
                x = stream[pos]
                y = stream[pos + 1]
                pos += 2
                q = x | ((y & 0xF0) << 4)
                n = (y & 0x0F) + MIN_MATCH
                if n > U - k:
                    n = U - k
                d = ((START + k - q) & 0xFFF) or WINDOW
                m = k - d
                if m >= 0 and d >= n:
                    out += out[m:m + n]
                else:
                    for t in range(n):
                        s = m + t
                        out.append(out[s] if s >= 0 else 0)
                k += n
    return bytes(out), pos


def encode(X, limit=None):
    """Compress X with the parse of SPEC 6.3. Returns the stream, or None as soon as it exceeds `limit` bytes.

    Candidate lists: for every 3-byte key, the positions holding it, in increasing order (appended as the parse
    passes them). Cand(i, r) is read from the end of that list: entries < r, nearest first, at most 256, while
    i - j <= 4095. Best = longest; a later (farther) candidate only replaces the current best if strictly longer,
    which gives "nearest first" among equal lengths."""
    X = bytes(X)
    N = len(X)
    chains = {}
    out = bytearray()
    ctrl_at = -1
    nitems = 8
    produced = 0
    inserted = 0          # positions [0, inserted) are in the chains
    last_key = N - MIN_MATCH   # positions > last_key have no key

    def best(i):
        """(length, distance) of Best(i, r) with the chains holding exactly the positions < r."""
        if i > last_key:
            return 0, 0
        lst = chains.get(X[i:i + 3])
        if not lst:
            return 0, 0
        maxlen = N - i
        if maxlen > MAX_MATCH:
            maxlen = MAX_MATCH
        target = X[i:i + maxlen]
        bl = 0
        bj = -1
        lo = len(lst) - MAX_CAND
        if lo < 0:
            lo = 0
        idx = len(lst) - 1
        while idx >= lo:
            j = lst[idx]
            idx -= 1
            if i - j > MAX_DIST:
                break
            if bl:
                # must beat bl: byte bl first (cheap), then the whole prefix
                if X[j + bl] != X[i + bl] or X[j:j + bl] != target[:bl]:
                    continue
            if X[j:j + maxlen] == target:
                return maxlen, i - j
            l = bl + 1 if bl else MIN_MATCH
            while X[j + l] == X[i + l]:
                l += 1
            bl = l
            bj = j
        return bl, (i - bj if bl else 0)

    def insert_upto(r):
        nonlocal inserted
        stop = min(r, last_key + 1)
        get = chains.get
        for p in range(inserted, stop):
            key = X[p:p + 3]
            lst = get(key)
            if lst is None:
                chains[key] = [p]
            else:
                lst.append(p)
        if r > inserted:
            inserted = r

    i = 0
    while i < N:
        l, d = best(i)
        literal = True
        if l >= MIN_MATCH:
            literal = False
            if i + 1 < N:
                l2, _ = best(i + 1)
                if l2 > l:
                    literal = True
        if nitems == 8:
            ctrl_at = len(out)
            out.append(0)
            nitems = 0
            if limit is not None and len(out) > limit:
                return None
        if literal:
            out[ctrl_at] |= 1 << nitems
            out.append(X[i])
            step = 1
        else:
            q = (START + produced - d) & 0xFFF
            out.append(q & 0xFF)
            out.append(((q >> 8) << 4) | (l - MIN_MATCH))
            step = l
        nitems += 1
        produced += step
        i += step
        insert_upto(i)
        if limit is not None and len(out) > limit:
            return None
    return bytes(out)
