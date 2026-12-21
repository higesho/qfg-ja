/* SCI0（QG2 の SCIV.EXE, SCI 1.000.072）の部分。qfg_jp.c から #include する。
 *
 * 表 RESOURCE.MAP: {u16 型 << 11 | 番号, u32 巻 << 26 | 位置} の 6 バイト、0xFF x6 で終わり
 * 巻 RESOURCE.00N の中: u16 型 << 11 | 番号, u16 圧縮後の長さ + 4, u16 長さ, u16 方式（0 なし, 1 HUFFMAN, 2 LZW1）, 中身
 * パッチファイル（FONT.000 など）: u8 型 | 0x80, u8 追加の見出しの長さ, 追加の見出し, 中身
 *
 * 手を入れたリソース（字体・TEXT・スクリプト）は RESOURCE.000 の写しの末尾に圧縮なしで足し、表をそこへ向ける。
 * スクリプトの文字列: 訳が元に収まればその場に書く。収まらなければ、終わりの印（型 0）の前に文字列の塊（型 5）を
 * 足してそこに置き、参照（lofsa / lofss の相対の引数、再配置表が指す語）を向け直す。
 */

/* ------------------------------------------------------------ 展開 */
typedef struct { const uint8_t *p; uint32_t n, pos; uint32_t bits; int cnt; } msb_t;
static uint32_t msb_get(msb_t *b, int k)
{
    uint32_t v = 0;
    while (k--) {
        if (!b->cnt) { b->bits = b->pos < b->n ? b->p[b->pos] : 0; b->pos++; b->cnt = 8; }
        v = (v << 1) | ((b->bits >> 7) & 1);
        b->bits = (b->bits << 1) & 0xff; b->cnt--;
    }
    return v;
}
/* HUFFMAN（方式 1）。成功で 1 */
static int sci0_huff(const uint8_t *in, uint32_t inl, uint8_t *out, uint32_t outl)
{
    uint32_t nn, o = 0;
    uint16_t term;
    const uint8_t *nodes;
    msb_t b;
    if (inl < 2) return 0;
    nn = in[0]; term = (uint16_t)(in[1] | 0x100);
    if (2 + nn * 2 > inl) return 0;
    nodes = in + 2;
    b.p = in + 2 + nn * 2; b.n = inl - 2 - nn * 2; b.pos = 0; b.cnt = 0; b.bits = 0;
    while (o < outl) {
        uint32_t idx = 0;
        uint16_t c;
        for (;;) {
            if (idx * 2 + 1 >= nn * 2) return 0;
            if (!nodes[idx * 2 + 1]) { c = nodes[idx * 2]; break; }
            if (msb_get(&b, 1)) {
                uint32_t nx = nodes[idx * 2 + 1] & 0x0f;
                if (!nx) { c = (uint16_t)(msb_get(&b, 8) | 0x100); break; }
                idx += nx;
            } else idx += nodes[idx * 2 + 1] >> 4;
        }
        if (c == term) break;
        out[o++] = (uint8_t)c;
    }
    return o == outl;
}
/* LZW1（方式 2）。ScummVM の unpackLZW1 と同じ手順 */
static int sci0_lzw1(const uint8_t *in, uint32_t inl, uint8_t *out, uint32_t outl)
{
    static uint16_t tokens[0x1004];
    static uint8_t lastchar[0x1004], stak[0x1014];
    msb_t b;
    uint32_t o = 0, numbits = 9, endtoken = 0x1ff, curtoken = 0x102, lastbits = 0;
    uint8_t lastc = 0;
    int state = 0;
    b.p = in; b.n = inl; b.pos = 0; b.cnt = 0; b.bits = 0;
    while (o < outl && b.pos <= inl) {
        uint32_t token, orig;
        int sp = 0;
        if (!state) {
            lastbits = msb_get(&b, (int)numbits);
            lastc = (uint8_t)lastbits;
            out[o++] = lastc;
            state = 1;
            continue;
        }
        token = msb_get(&b, (int)numbits);
        if (token == 0x101) break;
        if (token == 0x100) { state = 0; numbits = 9; endtoken = 0x1ff; curtoken = 0x102; continue; }
        orig = token;
        if (token >= curtoken) { stak[sp++] = lastc; token = lastbits; }
        while (token > 0xff && token < 0x1004 && sp < 0x1000) { stak[sp++] = lastchar[token]; token = tokens[token]; }
        lastc = (uint8_t)token;
        stak[sp++] = lastc;
        while (sp > 0 && o < outl) out[o++] = stak[--sp];
        if (curtoken <= endtoken) {
            tokens[curtoken] = (uint16_t)lastbits; lastchar[curtoken] = lastc;
            curtoken++;
            if (curtoken == endtoken && numbits < 12) { numbits++; endtoken = (endtoken << 1) + 1; }
        }
        lastbits = orig;
    }
    return o == outl;
}

/* ------------------------------------------------------------ 表と巻 */
typedef struct { uint8_t *b; uint32_t n; } vol0_t;
static vol0_t g_v0[8];
static void vol0_free(void)
{
    int i;
    for (i = 0; i < 8; i++) { free(g_v0[i].b); g_v0[i].b = NULL; g_v0[i].n = 0; }
}
static const vol0_t *vol0(const char *dir, int v)
{
    char p[MAX_PATH];
    if (v < 0 || v >= 8) return NULL;
    if (!g_v0[v].b) {
        wsprintfA(p, "%sRESOURCE.%03d", dir, v);
        g_v0[v].b = read_all(p, &g_v0[v].n);
    }
    return g_v0[v].b ? &g_v0[v] : NULL;
}
/* 表の項目の位置（無ければ -1） */
static int map0_ent(const uint8_t *map, uint32_t mn, int t, uint16_t n)
{
    uint32_t q;
    uint16_t id = (uint16_t)((t << 11) | n);
    for (q = 0; q + 6 <= mn; q += 6) {
        uint16_t i = *(const uint16_t*)(map + q);
        if (i == 0xffff) break;
        if (i == id) return (int)q;
    }
    return -1;
}
/* 巻の中のリソースを展開して返す */
static uint8_t *res0_get(const char *dir, const uint8_t *map, uint32_t mn, int t, uint16_t n, uint32_t *len)
{
    int q = map0_ent(map, mn, t, n);
    uint32_t e, off, psz, usz, me;
    const vol0_t *v;
    uint8_t *o;
    int ok = 0;
    if (q < 0) return NULL;
    e = *(const uint32_t*)(map + q + 2);
    v = vol0(dir, (int)(e >> 26));
    off = e & 0x3ffffff;
    if (!v || off + 8 > v->n) return NULL;
    psz = *(const uint16_t*)(v->b + off + 2);
    usz = *(const uint16_t*)(v->b + off + 4);
    me = *(const uint16_t*)(v->b + off + 6);
    if (psz < 4 || off + 4 + psz > v->n) return NULL;
    psz -= 4;
    o = (uint8_t*)malloc(usz + 16);
    if (me == 0) { memcpy(o, v->b + off + 8, usz <= psz ? usz : psz); ok = usz <= psz; }
    else if (me == 1) ok = sci0_huff(v->b + off + 8, psz, o, usz);
    else if (me == 2) ok = sci0_lzw1(v->b + off + 8, psz, o, usz);
    if (!ok) { dbg("res0 %d.%u: cannot unpack (method %u)\n", t, n, me); free(o); return NULL; }
    *len = usz;
    return o;
}
/* 写しの巻の末尾に足し、表を向ける */
static int put_res0(uint8_t *nm, uint32_t mn, int t, uint16_t n, const uint8_t *b, uint32_t bn, uint8_t *nv, uint32_t *nvn, uint32_t cap)
{
    int q = map0_ent(nm, mn, t, n);
    if (q < 0 || bn + 4 > 0xffff || *nvn + 8 + bn > cap || *nvn >= 0x3ffffffu) return 0;
    *(uint16_t*)(nv + *nvn) = (uint16_t)((t << 11) | n);
    *(uint16_t*)(nv + *nvn + 2) = (uint16_t)(bn + 4);
    *(uint16_t*)(nv + *nvn + 4) = (uint16_t)bn;
    *(uint16_t*)(nv + *nvn + 6) = 0;
    memcpy(nv + *nvn + 8, b, bn);
    *(uint32_t*)(nm + q + 2) = *nvn;          /* 巻 0 */
    *nvn += 8 + bn;
    return 1;
}

/* ------------------------------------------------------------ スクリプト */
/* 命令の引数（ScummVM の g_sci_opcode_formats）: 'v' は下位ビットで 1/2 バイト、'b' は 1 バイト */
static const char *op0_fmt(int o)
{
    switch (o) {
    case 0x17: case 0x18: case 0x19: case 0x1a: case 0x1c: case 0x1f: case 0x28: case 0x2c:
    case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: case 0x38: case 0x39: case 0x3a: return "v";
    case 0x20: case 0x21: case 0x22: case 0x2b: return "vb";
    case 0x23: return "vvb";
    case 0x25: case 0x2a: return "b";
    case 0x2d: return "vv";
    case 0x26: case 0x27: case 0x29: case 0x2f: case 0x3f: return NULL;
    }
    return o >= 0x40 ? "v" : "";
}
/* 命令の長さ（不正なら 0） */
static int op0_len(const uint8_t *d, uint32_t p, uint32_t end)
{
    int o = d[p] >> 1, sm = d[p] & 1, ln = 1;
    const char *f = op0_fmt(o);
    if (!f) return 0;
    for (; *f; f++) ln += (*f == 'b' || sm) ? 1 : 2;
    return p + ln <= end ? ln : 0;
}
/* 'S' 節: 作品名[4], u32 件数, {u16 番号, u16 位置, u32 元の crc, u16 長さ, 本文}（番号の順） */
/* 訳の後ろに空白を足してよいか（メニューの `^x などの書式や、末尾の意味がある文字列は避ける） */
static int sp_safe(const uint8_t *ja, uint16_t jl)
{
    uint16_t i;
    if (!jl) return 0;
    for (i = 0; i < jl; i++) if (ja[i] == '`' || ja[i] == '^' || ja[i] == '#' || ja[i] == ':') return 0;
    return 1;
}
static uint8_t *patch_script0(const uint8_t *s, uint32_t sn, const uint8_t *ent, int cnt, uint32_t *outn)
{
    uint8_t *o, *add;
    uint32_t p, term = 0, an = 0, base;
    int k, have_term = 0, grow_k = -1;
    /* 終わりの印 */
    for (p = 0; p + 2 <= sn;) {
        uint16_t t = *(const uint16_t*)(s + p), sz;
        if (t == 0) { term = p; have_term = 1; break; }
        if (p + 4 > sn) break;
        sz = *(const uint16_t*)(s + p + 2);
        if (sz < 4) break;
        p += sz;
    }
    if (!have_term) return NULL;
    o = (uint8_t*)malloc(sn + 65536 + 16);
    add = (uint8_t*)malloc(65536);
    memcpy(o, s, sn);
    base = term + 4;          /* 足す塊の中身の頭 */
    /* 読み込むときインタプリタは型 5 の塊の 0 区切りの文字列を一つずつヒープに写し、元の場所の頭 2 バイトに
     * ヒープ上の位置を書く。空の文字列があると、その 2 バイトが次の文字列の頭を壊す。
     * なので空の文字列を作らない: 短い訳の残りは空白の詰め物の文字列にし、1 バイトだけ余るときは訳の後ろに空白を足す。
     * 足す塊は偶数の長さにするため、先に足す長さの合計を数え、奇数なら 1 件に空白を足す */
    {
        const uint8_t *e2 = ent;
        uint32_t tot = 0;
        int last_safe = -1;
        for (k = 0; k < cnt; k++, e2 += 10 + *(const uint16_t*)(e2 + 8)) {
            uint16_t off = *(const uint16_t*)(e2 + 2), jl = *(const uint16_t*)(e2 + 8);
            uint32_t ol = 0;
            if (off >= term) continue;
            while (off + ol < sn && s[off + ol]) ol++;
            if (crc32(s + off, ol) != *(const uint32_t*)(e2 + 4)) continue;
            if (jl == ol || jl + 2 <= ol) continue;
            if (jl + 1 == ol && sp_safe(e2 + 10, jl)) continue;
            tot += jl + 1u;
            if (sp_safe(e2 + 10, jl)) last_safe = k;
        }
        grow_k = (tot & 1) ? last_safe : -1;
    }
    for (k = 0; k < cnt; k++, ent += 10 + *(const uint16_t*)(ent + 8)) {
        uint16_t off = *(const uint16_t*)(ent + 2), jl = *(const uint16_t*)(ent + 8);
        uint32_t crc = *(const uint32_t*)(ent + 4), ol = 0, pos, q;
        const uint8_t *ja = ent + 10;
        if (off >= term) continue;
        while (off + ol < sn && s[off + ol]) ol++;
        if (crc32(s + off, ol) != crc) { dbg("script0: string at %04x differs\n", off); continue; }
        if (jl == ol) { memcpy(o + off, ja, jl); continue; }
        if (jl + 2 <= ol) { memcpy(o + off, ja, jl); o[off + jl] = 0; memset(o + off + jl + 1, ' ', ol - jl - 1); continue; }
        if (jl + 1 == ol && sp_safe(ja, jl)) { memcpy(o + off, ja, jl); o[off + jl] = ' '; continue; }
        if (base + an + jl + 1 + 2 + (sn - term) > 0xfff0) continue;
        pos = base + an;
        memcpy(add + an, ja, jl); an += jl;
        if (k == grow_k) add[an++] = ' ';
        add[an++] = 0;
        /* 参照を向け直す: 符号の塊の lofsa / lofss と、再配置表 */
        for (p = 0; p + 4 <= term;) {
            uint16_t t = *(const uint16_t*)(s + p), sz = *(const uint16_t*)(s + p + 2);
            if (t == 2) {
                for (q = p + 4; q < p + sz;) {
                    int ln = op0_len(s, q, p + sz), o2 = s[q] >> 1;
                    if (!ln) break;
                    if ((o2 == 0x39 || o2 == 0x3a) && !(s[q] & 1)) {
                        uint16_t tgt = (uint16_t)(q + 3 + *(const int16_t*)(s + q + 1));
                        if (tgt == off) *(int16_t*)(o + q + 1) = (int16_t)(pos - (q + 3));
                    }
                    q += (uint32_t)ln;
                }
            } else if (t == 8 && sz >= 6) {
                uint16_t n = *(const uint16_t*)(s + p + 4), i;
                for (i = 0; i < n && p + 6 + 2u * i + 2 <= p + sz; i++) {
                    uint16_t at = *(const uint16_t*)(s + p + 6 + 2 * i);
                    if (at + 2u <= term && *(const uint16_t*)(s + at) == off) *(uint16_t*)(o + at) = (uint16_t)pos;
                }
            }
            p += sz;
        }
    }
    if (an) {
        if (an & 1) { dbg("script0: odd string block\n"); add[an++] = 0; }
        memcpy(o + base + an, s + term, sn - term);           /* 終わりの印から後ろ */
        *(uint16_t*)(o + term) = 5;
        *(uint16_t*)(o + term + 2) = (uint16_t)(4 + an);
        memcpy(o + base, add, an);
        *outn = sn + 4 + an;
    } else *outn = sn;
    free(add);
    return o;
}
/* 'X' 節（TEXT）: 作品名[4], u32 件数, {u16 番号, u16 行, u32 元の crc, u16 長さ, 本文}（番号・行の順） */
static uint8_t *patch_text0(const uint8_t *s, uint32_t sn, const uint8_t *ent, int cnt, uint32_t *outn)
{
    uint8_t *o = (uint8_t*)malloc(sn * 4 + 65536);
    uint32_t p = 0, w = 0;
    int line = 0, k = 0;
    while (p < sn) {
        uint32_t e = p;
        while (e < sn && s[e]) e++;
        while (k < cnt && *(const uint16_t*)(ent + 2) < line) { k++; ent += 10 + *(const uint16_t*)(ent + 8); }
        if (k < cnt && *(const uint16_t*)(ent + 2) == line && crc32(s + p, e - p) == *(const uint32_t*)(ent + 4)) {
            uint16_t jl = *(const uint16_t*)(ent + 8);
            memcpy(o + w, ent + 10, jl); w += jl;
        } else {
            memcpy(o + w, s + p, e - p); w += e - p;
        }
        if (e < sn) o[w++] = 0;
        p = e + 1;
        line++;
        if (w > 0xfff0) { free(o); return NULL; }
    }
    *outn = w;
    return o;
}
/* 節の中の番号 n の項目の最初と件数（'S' 'X' 共通の形） */
static const uint8_t *sec_ents(const uint8_t *hs, uint16_t n, int *cnt)
{
    return heap_ents(hs, n, cnt);
}

/* ------------------------------------------------------------ 写しを作る */
static char g_font0copy[MAX_PATH];
static int build_resources0(const char *dir, const game_t *gm)
{
    char mp[MAX_PATH], gd[MAX_PATH];
    uint8_t *map, *nm, *nv;
    const vol0_t *v0;
    uint32_t mn, nvn, cap, q;
    const uint8_t *ss = sec_of(g_ssec, g_nssec, gm->id), *xs = sec_of(g_xsec, g_nxsec, gm->id);
    uint32_t key = g_blob_crc;
    if (g_built) return g_built > 0;
    g_built = -1;
    wsprintfA(mp, "%sRESOURCE.MAP", dir);
    map = read_all(mp, &mn);
    v0 = vol0(dir, 0);
    if (!map || !v0) { free(map); vol0_free(); return 0; }
    wsprintfA(gd, "%s\\%s", g_dir, gm->id);
    CreateDirectoryA(gd, NULL);
    wsprintfA(g_mapcopy, "%s\\%08X_%u_RESOURCE.MAP", gd, key, mn);
    wsprintfA(g_volcopy, "%s\\%08X_%u_RESOURCE.000", gd, key, v0->n);
    wsprintfA(g_font0copy, "%s\\%08X_FONT.000", gd, key);
    if (file_exists(g_mapcopy) && file_exists(g_volcopy)) {
        /* 字体の幅だけ読み直す（写しの字体は巻 0 の写しに圧縮なしで入っている） */
        uint32_t a, b;
        uint8_t *m2 = read_all(g_mapcopy, &a), *v2 = read_all(g_volcopy, &b), *f2;
        if (m2 && v2) {
            for (q = 0; q + 6 <= a && *(const uint16_t*)(m2 + q) != 0xffff; q += 6) {
                uint16_t id = *(const uint16_t*)(m2 + q);
                uint32_t e = *(const uint32_t*)(m2 + q + 2), off = e & 0x3ffffff;
                if ((id >> 11) == 7 && !(e >> 26) && off + 8 <= b && !*(const uint16_t*)(v2 + off + 6)) {
                    uint16_t ul = *(const uint16_t*)(v2 + off + 4);
                    if (off + 8 + ul <= b) font_w_set((uint16_t)(id & 0x7ff), v2 + off + 8, ul);
                }
            }
        }
        free(m2); free(v2);
        if ((f2 = read_all(g_font0copy, &a)) != NULL) { if (a > 2) font_w_set(0, f2 + 2, a - 2); free(f2); }
        free(map); vol0_free();
        g_built = 1;
        dbg("resources0 cached %s\n", g_volcopy);
        return 1;
    }
    {   /* 前の版の写しを消す */
        char pat[MAX_PATH], old[MAX_PATH];
        WIN32_FIND_DATAA fd;
        HANDLE fh;
        wsprintfA(pat, "%s\\????????_*", gd);
        fh = FindFirstFileA(pat, &fd);
        if (fh != INVALID_HANDLE_VALUE) {
            do {
                if (strstr(fd.cFileName, "RESOURCE.") || strstr(fd.cFileName, "FONT.")) { wsprintfA(old, "%s\\%s", gd, fd.cFileName); DeleteFileA(old); }
            } while (FindNextFileA(fh, &fd));
            FindClose(fh);
        }
    }
    cap = v0->n + 8u * 1024 * 1024;
    nv = (uint8_t*)malloc(cap);
    nm = (uint8_t*)malloc(mn);
    memcpy(nv, v0->b, v0->n);
    memcpy(nm, map, mn);
    nvn = v0->n;
    for (q = 0; q + 6 <= mn; q += 6) {
        uint16_t id = *(const uint16_t*)(map + q), n = (uint16_t)(id & 0x7ff);
        int t = id >> 11, cnt = 0;
        const uint8_t *e = NULL;
        uint8_t *raw, *res = NULL;
        uint32_t ln, rl = 0;
        if (id == 0xffff) break;
        if (t == 2) { e = sec_ents(ss, n, &cnt); if (!e) continue; }
        else if (t == 3) { e = sec_ents(xs, n, &cnt); if (!e) continue; }
        else if (t != 7) continue;
        raw = res0_get(dir, map, mn, t, n, &ln);
        if (!raw) continue;
        if (t == 7) res = build_font(raw, ln, &rl);
        else if (t == 2) res = patch_script0(raw, ln, e, cnt, &rl);
        else res = patch_text0(raw, ln, e, cnt, &rl);
        if (res && put_res0(nm, mn, t, n, res, rl, nv, &nvn, cap) && t == 7) font_w_set(n, res, rl);
        if (!res) dbg("res0 %d.%u: patch failed\n", t, n);
        free(res); free(raw);
    }
    /* 字体のパッチファイル FONT.000 */
    {
        char fp[MAX_PATH];
        uint32_t fn, rl;
        uint8_t *fb, *res;
        wsprintfA(fp, "%sFONT.000", dir);
        fb = read_all(fp, &fn);
        if (fb && fn > 2u + fb[1] && (fb[0] & 0x7f) == 7) {
            res = build_font(fb + 2 + fb[1], fn - 2 - fb[1], &rl);
            if (res) {
                uint8_t *ob = (uint8_t*)malloc(rl + 2);
                ob[0] = fb[0]; ob[1] = 0;
                memcpy(ob + 2, res, rl);
                write_all(g_font0copy, ob, rl + 2);
                font_w_set(0, res, rl);
                free(ob); free(res);
            }
        }
        free(fb);
    }
    if (!write_all(g_volcopy, nv, nvn) || !write_all(g_mapcopy, nm, mn)) { free(nv); free(nm); free(map); vol0_free(); return 0; }
    free(nv); free(nm); free(map); vol0_free();
    g_built = 1;
    dbg("resources0 built %s (-> %u)\n", g_volcopy, nvn);
    return 1;
}

/* ------------------------------------------------------------ LZEXE 0.91 を元の MZ に戻す */
static uint8_t *unlzexe(const uint8_t *b, uint32_t n, uint32_t *outn)
{
    uint32_t hdr, up, src, p, q, o = 0, cap = 1u << 20, nrel = 0, nh, tot;
    uint16_t cs, oip, ocs, osp, oss, csz, bits;
    int cnt;
    uint8_t *img, *r;
    uint32_t *rel;
    uint32_t seg = 0, off = 0;
    if (n < 0x40 || memcmp(b + 0x1c, "LZ91", 4)) return NULL;
    hdr = (uint32_t)(*(const uint16_t*)(b + 8)) * 16;
    cs = *(const uint16_t*)(b + 0x16);
    up = hdr + (uint32_t)cs * 16;
    if (up + 0x158 > n) return NULL;
    oip = *(const uint16_t*)(b + up); ocs = *(const uint16_t*)(b + up + 2);
    osp = *(const uint16_t*)(b + up + 4); oss = *(const uint16_t*)(b + up + 6);
    csz = *(const uint16_t*)(b + up + 8);
    src = hdr + ((uint32_t)cs - csz) * 16;
    if (src >= n) return NULL;
    img = (uint8_t*)malloc(cap);
    p = src;
    bits = *(const uint16_t*)(b + p); p += 2; cnt = 16;
#define LZ_BIT(v) do { v = bits & 1; if (--cnt == 0) { if (p + 2 > n) goto bad; bits = *(const uint16_t*)(b + p); p += 2; cnt = 16; } else bits >>= 1; } while (0)
    for (;;) {
        int bt, len;
        int32_t span;
        LZ_BIT(bt);
        if (bt) { if (p >= n || o >= cap) goto bad; img[o++] = b[p++]; continue; }
        LZ_BIT(bt);
        if (!bt) {
            int b1, b2;
            LZ_BIT(b1); LZ_BIT(b2);
            len = (b1 << 1 | b2) + 2;
            if (p >= n) goto bad;
            span = (int32_t)b[p++] - 0x100;
        } else {
            uint8_t lo, hi;
            if (p + 2 > n) goto bad;
            lo = b[p]; hi = b[p + 1]; p += 2;
            span = (int32_t)(lo | ((hi & 0xf8) << 5) | 0xe000) - 0x10000;
            len = hi & 7;
            if (!len) {
                if (p >= n) goto bad;
                len = b[p++];
                if (!len) break;
                if (len == 1) continue;
                len++;
            } else len += 2;
        }
        if ((int32_t)o + span < 0 || o + len > cap) goto bad;
        while (len--) { img[o] = img[o + span]; o++; }
    }
#undef LZ_BIT
    /* 再配置表 */
    rel = (uint32_t*)malloc(65536 * 4);
    q = up + 0x158;
    for (;;) {
        uint32_t s;
        if (q >= n) { free(rel); goto bad; }
        s = b[q++];
        if (!s) {
            if (q + 2 > n) { free(rel); goto bad; }
            s = *(const uint16_t*)(b + q); q += 2;
            if (!s) { seg += 0x0fff; continue; }
            if (s == 1) break;
        }
        off += s;
        seg += (off & ~0x0fu) >> 4;
        off &= 0x0f;
        if (nrel < 65536) rel[nrel++] = (seg << 16) | off;
    }
    nh = (0x1c + 4 * nrel + 0x1ff) & ~0x1ffu;
    tot = nh + o;
    r = (uint8_t*)calloc(1, tot);
    *(uint16_t*)(r + 0) = 0x5a4d;
    *(uint16_t*)(r + 2) = (uint16_t)(tot % 512);
    *(uint16_t*)(r + 4) = (uint16_t)((tot + 511) / 512);
    *(uint16_t*)(r + 6) = (uint16_t)nrel;
    *(uint16_t*)(r + 8) = (uint16_t)(nh / 16);
    *(uint16_t*)(r + 0x0a) = *(const uint16_t*)(b + 0x0a);
    *(uint16_t*)(r + 0x0c) = *(const uint16_t*)(b + 0x0c);
    *(uint16_t*)(r + 0x0e) = oss;
    *(uint16_t*)(r + 0x10) = osp;
    *(uint16_t*)(r + 0x14) = oip;
    *(uint16_t*)(r + 0x16) = ocs;
    *(uint16_t*)(r + 0x18) = 0x1c;
    for (q = 0; q < nrel; q++) {
        *(uint16_t*)(r + 0x1c + 4 * q) = (uint16_t)(rel[q] & 0xffff);
        *(uint16_t*)(r + 0x1e + 4 * q) = (uint16_t)(rel[q] >> 16);
    }
    memcpy(r + nh, img, o);
    free(rel); free(img);
    *outn = tot;
    return r;
bad:
    free(img);
    return NULL;
}
