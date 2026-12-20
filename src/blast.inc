/* PKWARE DCL explode（SCI1.1 の圧縮 18/19/20 を解く）。qfg_jp.c から #include する。
 * Altered version based on zlib contrib/blast.c by Mark Adler (zlib license):
 *   Copyright (C) 2003, 2012, 2013 Mark Adler
 *   This software is provided 'as-is', without any express or implied warranty. In no event will the authors be held
 *   liable for any damages arising from the use of this software. Permission is granted to anyone to use this software
 *   for any purpose, including commercial applications, and to alter it and redistribute it freely, subject to the
 *   following restrictions: 1. The origin of this software must not be misrepresented; you must not claim that you wrote
 *   the original software. 2. Altered source versions must be plainly marked as such, and must not be misrepresented as
 *   being the original software. 3. This notice may not be removed or altered from any source distribution.
 * 変更点: 入出力をメモリの配列にした（出力の上限つき）。 */
#define BL_MAXBITS 13
typedef struct { short count[BL_MAXBITS + 1]; short symbol[256]; } bl_huff;
typedef struct {
    const uint8_t *in; uint32_t inlen, pos;
    int bitbuf, bitcnt;
    uint8_t *out; uint32_t outlen, outpos;
    int err;
} bl_state;

static int bl_bits(bl_state *s, int need)
{
    int val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->pos >= s->inlen) { s->err = 1; return 0; }
        val |= (int)s->in[s->pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return val & ((1 << need) - 1);
}
static int bl_decode(bl_state *s, const bl_huff *h)
{
    int len = 1, code = 0, first = 0, count, index = 0, bitbuf = s->bitbuf, left = s->bitcnt;
    const short *next = h->count + 1;
    for (;;) {
        while (left--) {
            code |= (bitbuf & 1) ^ 1;
            bitbuf >>= 1;
            count = *next++;
            if (code < first + count) {
                s->bitbuf = bitbuf;
                s->bitcnt = (s->bitcnt - len) & 7;
                return h->symbol[index + (code - first)];
            }
            index += count; first += count; first <<= 1; code <<= 1;
            len++;
        }
        left = (BL_MAXBITS + 1) - len;
        if (left == 0) { s->err = 1; return 0; }
        if (s->pos >= s->inlen) { s->err = 1; return 0; }
        bitbuf = s->in[s->pos++];
        if (left > 8) left = 8;
    }
}
static void bl_construct(bl_huff *h, const uint8_t *rep, int n)
{
    int symbol = 0, len, left;
    short offs[BL_MAXBITS + 1];
    uint8_t length[256];
    do {
        len = *rep++;
        left = (len >> 4) + 1;
        len &= 15;
        do { length[symbol++] = (uint8_t)len; } while (--left);
    } while (--n);
    n = symbol;
    for (len = 0; len <= BL_MAXBITS; len++) h->count[len] = 0;
    for (symbol = 0; symbol < n; symbol++) h->count[length[symbol]]++;
    offs[1] = 0;
    for (len = 1; len < BL_MAXBITS; len++) offs[len + 1] = offs[len] + h->count[len];
    for (symbol = 0; symbol < n; symbol++) if (length[symbol] != 0) h->symbol[offs[length[symbol]]++] = (short)symbol;
}
/* 解いたバイト数を返す（壊れていれば -1） */
static int blast_mem(const uint8_t *in, uint32_t inlen, uint8_t *out, uint32_t outlen)
{
    static int virgin = 1;
    static bl_huff litcode, lencode, distcode;
    static const uint8_t litlen[] = {
        11, 124, 8, 7, 28, 7, 188, 13, 76, 4, 10, 8, 12, 10, 12, 10, 8, 23, 8,
        9, 7, 6, 7, 8, 7, 6, 55, 8, 23, 24, 12, 11, 7, 9, 11, 12, 6, 7, 22, 5,
        7, 24, 6, 11, 9, 6, 7, 22, 7, 11, 38, 7, 9, 8, 25, 11, 8, 11, 9, 12,
        8, 12, 5, 38, 5, 38, 5, 11, 7, 5, 6, 21, 6, 10, 53, 8, 7, 24, 10, 27,
        44, 253, 253, 253, 252, 252, 252, 13, 12, 45, 12, 45, 12, 61, 12, 45,
        44, 173};
    static const uint8_t lenlen[] = {2, 35, 36, 53, 38, 23};
    static const uint8_t distlen[] = {2, 20, 53, 230, 247, 151, 248};
    static const short base[16] = {3, 2, 4, 5, 6, 7, 8, 9, 10, 12, 16, 24, 40, 72, 136, 264};
    static const char extra[16] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8};
    bl_state st, *s = &st;
    int lit, dict, symbol, len;
    uint32_t dist;
    if (virgin) {
        bl_construct(&litcode, litlen, sizeof litlen);
        bl_construct(&lencode, lenlen, sizeof lenlen);
        bl_construct(&distcode, distlen, sizeof distlen);
        virgin = 0;
    }
    memset(s, 0, sizeof *s);
    s->in = in; s->inlen = inlen; s->out = out; s->outlen = outlen;
    lit = bl_bits(s, 8);
    dict = bl_bits(s, 8);
    if (s->err || lit > 1 || dict < 4 || dict > 6) return -1;
    for (;;) {
        if (bl_bits(s, 1)) {
            symbol = bl_decode(s, &lencode);
            len = base[symbol] + bl_bits(s, extra[symbol]);
            if (len == 519) break;
            symbol = len == 2 ? 2 : dict;
            dist = (uint32_t)(bl_decode(s, &distcode) << symbol);
            dist += (uint32_t)bl_bits(s, symbol);
            dist++;
            if (s->err || dist > s->outpos) return -1;
            while (len--) {
                if (s->outpos >= s->outlen) return (int)s->outpos;
                s->out[s->outpos] = s->out[s->outpos - dist];
                s->outpos++;
            }
        } else {
            symbol = lit ? bl_decode(s, &litcode) : bl_bits(s, 8);
            if (s->err) return -1;
            if (s->outpos >= s->outlen) return (int)s->outpos;
            s->out[s->outpos++] = (uint8_t)symbol;
        }
        if (s->err) return -1;
    }
    return (int)s->outpos;
}
