/* ------------------------------------------------------------ QG4: 32 ビットのインタプリタ（DOS/4GW の SIERRA.EXE、SCI32 の作り）
 * qfg_jp.c から #include する。
 *
 * 表（RESOURCE.MAP）: 型の見出しの型に 0x80 が付かない（0x07 字体, 0x0F メッセージ）。項目は 6 バイト（u16 番号, u32 (巻 << 28) | 位置）。
 * 巻（RESOURCE.000）: u8 型, u16 番号, u32 圧縮後の長さ, u32 長さ, u16 方式（32 = STACpack/LZS）, 中身。
 * 字体: 頭の u16 3 つ（最初の字, 字の数, 高さ）の後に字の位置の表。作り直した字体は 256 字だが、字の数は 255 と書く
 *       （インタプリタは 0..字の数 を数えて幅の表 [文字の物+0x54+c] を埋めるので、256 と書くと表の外に 1 バイト書く）。
 *       字の数を見て飛ばす所は、差し込みの中で 0..255 を通すようにする。
 * 差し込み（型で探す）:
 *  - 1 字を描く所（文字の物 esi, 字 [ebp+18], 字体 edx）: 字の範囲を確かめて、字の形の位置を出す所をコールバックにする
 *  - 行の折り返し（GetLongest(文字の物, int *位置, 幅)）: 頭をコールバックにし、C で数えて戻る
 * 文字の物: +0x0E 文字のハンドル, +0x24 字体の番号, +0x44 x, +0x46 y, +0x48 高さ, +0x4C/+0x50 字の範囲, +0x54 幅の表[256]
 * ハンドル: [[ハンドル表の変数] + 8] + h * 32 + 4 が中身の番地 */


static uint32_t g_v_htab;           /* ハンドル表を指す変数の番地（ファイルの上の値、再配置の前） */
static uint32_t g_v_htab_rt;        /* 同じ、実行時（最初の呼び出しで読む） */
static uint32_t g_dc_skip;          /* 1 字を描く所: 描かずに抜ける所（コールバックの後ろからの差） */

static __inline uint32_t rd(uint32_t a) { return (uint32_t)rw(a) | ((uint32_t)rw(a + 2) << 16); }
static __inline void wd(uint32_t a, uint32_t v) { ww(a, (uint16_t)v); ww(a + 2, (uint16_t)(v >> 16)); }

static uint32_t lzs_bits(const uint8_t *s, uint32_t sn, uint32_t *bp, int n)
{
    uint32_t v = 0;
    while (n--) {
        uint32_t i = *bp >> 3;
        uint8_t b = i < sn ? s[i] : 0;
        v = (v << 1) | ((b >> (7 - (*bp & 7))) & 1);
        (*bp)++;
    }
    return v;
}
/* STACpack（LZS）。ビットは上位から読む。戻り: 出した長さ */
static int lzs_mem(const uint8_t *s, uint32_t sn, uint8_t *d, uint32_t on)
{
    uint32_t bp = 0, nb = sn * 8, o = 0;
#define LZB(n) lzs_bits(s, sn, &bp, (n))
    while (o < on && bp < nb) {
        if (LZB(1)) {
            uint32_t off = LZB(1) ? LZB(7) : LZB(11), n, k;
            if (off == 0) break;
            k = LZB(2);
            if (k < 3) n = k + 2;
            else {
                k = LZB(2);
                if (k < 3) n = k + 5;
                else { uint32_t x; n = 8; do { x = LZB(4); n += x; } while (x == 15); }
            }
            if (off > o) return -1;
            while (n-- && o < on) { d[o] = d[o - off]; o++; }
        } else d[o++] = (uint8_t)LZB(8);
    }
#undef LZB
    return (int)o;
}

/* 作り直した字体の幅（256 字分。字の数の欄は 255 なので自分で読む） */
static void font_w_set32(uint16_t n, const uint8_t *f, uint32_t len)
{
    int i, c;
    fontw_t *e = NULL;
    for (i = 0; i < MAXF; i++) if (g_fw[i].used && g_fw[i].num == n) { e = &g_fw[i]; break; }
    for (i = 0; !e && i < MAXF; i++) if (!g_fw[i].used) e = &g_fw[i];
    if (!e || len < 6 + 512) return;
    e->used = 1; e->num = n; e->height = *(const uint16_t*)(f + 4);
    for (c = 0; c < 256; c++) {
        uint16_t o = *(const uint16_t*)(f + 6 + 2 * c);
        e->w[c] = o < len ? f[o] : 0;
    }
}

/* 巻の中のリソースを取り出す（13 バイトの見出し）。戻り: malloc した中身、*ul に長さ */
static uint8_t *vol32_get(const uint8_t *vol, uint32_t vn, uint32_t off, uint32_t *ul)
{
    uint32_t pl, u;
    uint16_t me;
    uint8_t *raw;
    int got = -1;
    if (off + 13 > vn) return NULL;
    pl = *(const uint32_t*)(vol + off + 3);
    u = *(const uint32_t*)(vol + off + 7);
    me = *(const uint16_t*)(vol + off + 11);
    if (off + 13 + pl > vn || u > 0x1000000) return NULL;
    raw = (uint8_t*)malloc(u + 16);
    if (me == 0) { memcpy(raw, vol + off + 13, u); got = (int)u; }
    else if (me == 32) got = lzs_mem(vol + off + 13, pl, raw, u);
    if (got != (int)u) { dbg("res at %x: cannot unpack (method %u)\n", off, me); free(raw); return NULL; }
    *ul = u;
    return raw;
}
static void load_fonts32(const uint8_t *map, uint32_t mn, const uint8_t *vol, uint32_t vn)
{
    uint32_t p = 0;
    while (p + 3 <= mn && map[p] != 0xff) {
        uint8_t t = map[p];
        uint16_t o = *(const uint16_t*)(map + p + 1), e = *(const uint16_t*)(map + p + 4);
        uint32_t q;
        if (t == 0x07)
            for (q = o; q + 6 <= e; q += 6) {
                uint32_t ent = *(const uint32_t*)(map + q + 2), ul;
                uint8_t *f;
                if (ent >> 28) continue;
                f = vol32_get(vol, vn, ent & 0x0fffffffu, &ul);
                if (f) { font_w_set32(*(const uint16_t*)(map + q), f, ul); free(f); }
            }
        p += 3;
    }
}
static void del_copies(const char *gd, const char *mask)
{
    char pat[MAX_PATH], old[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE fh;
    wsprintfA(pat, "%s\\%s", gd, mask);
    fh = FindFirstFileA(pat, &fd);
    if (fh == INVALID_HANDLE_VALUE) return;
    do { wsprintfA(old, "%s\\%s", gd, fd.cFileName); DeleteFileA(old); } while (FindNextFileA(fh, &fd));
    FindClose(fh);
}
/* RESOURCE.MAP / RESOURCE.000 の写し: 訳のあるメッセージと、作り直した字体を巻の末尾に足す（圧縮なし） */
static int build_resources32(const char *dir, const game_t *gm)
{
    char mp[MAX_PATH], vp[MAX_PATH], gd[MAX_PATH];
    uint8_t *map, *vol, *nv, *nm;
    uint32_t mn, vn, nvn, cap, p;
    const uint8_t *ms = msec_of(gm->id), *hs = hsec_of(gm->id);
    int hc = 0;
    uint32_t key = g_blob_crc;
    if (g_built) return g_built > 0;
    g_built = -1;
    wsprintfA(mp, "%sRESOURCE.MAP", dir);
    wsprintfA(vp, "%sRESOURCE.000", dir);
    map = read_all(mp, &mn);
    vol = read_all(vp, &vn);
    if (!map || !vol) { free(map); free(vol); return 0; }
    wsprintfA(gd, "%s\\%s", g_dir, gm->id);
    CreateDirectoryA(gd, NULL);
    wsprintfA(g_mapcopy, "%s\\%08X_%u_RESOURCE.MAP", gd, key, mn);
    wsprintfA(g_volcopy, "%s\\%08X_%u_RESOURCE.000", gd, key, vn);
    if (file_exists(g_mapcopy) && file_exists(g_volcopy)) {
        uint32_t a, b;
        uint8_t *m2 = read_all(g_mapcopy, &a), *v2 = read_all(g_volcopy, &b);
        if (m2 && v2) load_fonts32(m2, a, v2, b);
        free(m2); free(v2); free(map); free(vol);
        g_built = 1;
        dbg("resources cached %s\n", g_volcopy);
        return 1;
    }
    del_copies(gd, "????????_*_RESOURCE.*");
    cap = vn + 4u * 1024 * 1024;
    nv = (uint8_t*)malloc(cap);
    nm = (uint8_t*)malloc(mn);
    memcpy(nv, vol, vn);
    memcpy(nm, map, mn);
    nvn = vn;
    p = 0;
    while (p + 3 <= mn && map[p] != 0xff) {
        uint8_t t = map[p];
        uint16_t o = *(const uint16_t*)(map + p + 1), e = *(const uint16_t*)(map + p + 4);
        uint32_t q;
        if (t == 0x07 || t == 0x0f || t == 0x11)
            for (q = o; q + 6 <= e; q += 6) {
                uint16_t num = *(const uint16_t*)(map + q);
                uint32_t ent = *(const uint32_t*)(map + q + 2), ul, rl = 0;
                uint8_t *raw, *res = NULL;
                if (ent >> 28) continue;
                if (t == 0x0f && !msg_of(ms, num)) continue;
                if (t == 0x11 && !heap_ents(hs, num, &hc)) continue;
                raw = vol32_get(vol, vn, ent & 0x0fffffffu, &ul);
                if (!raw) continue;
                if (t == 0x07) {
                    res = build_font(raw, ul, &rl);
                    if (res) { font_w_set32(num, res, rl); *(uint16_t*)(res + 2) = 255; }
                } else if (t == 0x11) {   /* heap の文字列: 訳が元の長さに収まるものだけ、その場で替える（参照は動かさない） */
                    const uint8_t *en = heap_ents(hs, num, &hc);
                    int k;
                    res = (uint8_t*)malloc(ul); memcpy(res, raw, ul); rl = ul;
                    for (k = 0; k < hc; k++, en += 10 + *(const uint16_t*)(en + 8)) {
                        uint16_t off = *(const uint16_t*)(en + 2), jl = *(const uint16_t*)(en + 8);
                        uint32_t ol = 0;
                        while (off + ol < ul && raw[off + ol]) ol++;
                        if (off >= ul || crc32(raw + off, ol) != *(const uint32_t*)(en + 4)) { dbg("heap %u: string at %04x differs\n", num, off); continue; }
                        if (jl > ol) { dbg("heap %u: %04x too long\n", num, off); continue; }
                        memcpy(res + off, en + 10, jl); memset(res + off + jl, 0, ol - jl);
                    }
                } else res = make_msg(raw, ul, msg_of(ms, num), &rl);
                free(raw);
                if (res && nvn + 14 + rl < cap && nvn < 0x0fffffffu) {
                    nv[nvn] = t;
                    *(uint16_t*)(nv + nvn + 1) = num;
                    *(uint32_t*)(nv + nvn + 3) = rl;
                    *(uint32_t*)(nv + nvn + 7) = rl;
                    *(uint16_t*)(nv + nvn + 11) = 0;
                    memcpy(nv + nvn + 13, res, rl);
                    *(uint32_t*)(nm + q + 2) = nvn;
                    nvn += 13 + rl;
                }
                free(res);
            }
        p += 3;
    }
    if (!write_all(g_volcopy, nv, nvn) || !write_all(g_mapcopy, nm, mn)) { free(nv); free(nm); free(map); free(vol); return 0; }
    free(nv); free(nm); free(map); free(vol);
    g_built = 1;
    dbg("resources built %s (%u -> %u)\n", g_volcopy, vn, nvn);
    return 1;
}

/* 1 字を描く所の差し込み。コールバックの後ろ（EIP）から: +27 が字の形の 2 バイト目を読む所、g_dc_skip が抜ける所 */
/* ---- 16 ドット表示（hires.inc）のための位置探し
 * SCI32 は字を文字の絵（ビットマップ）に描き、それを画面のどこかに置く。描いた時には画面の位置が分からないので、
 * 絵ごとに（描く先のハンドル）字と絵の中の位置を覚えておき、1 コマごとに画面（拡大前）でその並びを探す。
 * 見つかった位置で rec_add すれば、あとは hires.inc が今までどおり確かめて描き直す */
#define TG_N 192
#define TG_C 128
#define TG_MAX 400
typedef struct { uint16_t h; int n, last, born, done; int ox, oy; int16_t x[TG_MAX], y[TG_MAX]; uint16_t g[TG_MAX]; uint8_t sh[TG_MAX]; } tgrp_t;   /* sh: 影（同じ字を 1 点ずらして描いたもの） */
static tgrp_t g_tg[TG_N];
static int g_tgf;                 /* コマの番号 */
static uint32_t g_tc_sig[TG_C];   /* 見つけた字の並び（sig）と画面の位置: 同じ並びの絵は先にそこを確かめる */
static int16_t g_tc_x[TG_C], g_tc_y[TG_C];
static int g_tc_n;
static uint32_t tg_sig(const tgrp_t *t)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i < t->n; i++) {
        if (t->sh[i]) continue;
        h = (h ^ t->g[i]) * 16777619u; h = (h ^ (uint16_t)t->x[i]) * 16777619u; h = (h ^ (uint16_t)t->y[i]) * 16777619u;
    }
    return h;
}
static void tg_add(uint16_t h, int x, int y, int g)
{
    int i, k = -1, old = -1;
    if (!g_hires) return;
    for (i = 0; i < TG_N; i++) if (g_tg[i].n && g_tg[i].h == h && g_tgf - g_tg[i].last <= 2) { k = i; break; }
    if (k < 0) {
        for (i = 0; i < TG_N; i++) if (!g_tg[i].n) { k = i; break; }
        if (k < 0) { for (i = 0; i < TG_N; i++) if (g_tgf - g_tg[i].last > old) { old = g_tgf - g_tg[i].last; k = i; } }
#ifdef QF_TEST
        if (g_tg[k].n) dbg("tg evict h %u n %d age %d\n", g_tg[k].h, g_tg[k].n, g_tgf - g_tg[k].born);
        { static int nn; if (nn++ < 400) dbg("tg new h %u g %d at %d,%d\n", h, g, x, y); }
#endif
        g_tg[k].n = 0; g_tg[k].h = h; g_tg[k].born = g_tgf; g_tg[k].done = 0; g_tg[k].ox = g_tg[k].oy = -9999;
    }
    if (g_tg[k].n < TG_MAX) {
        tgrp_t *t = &g_tg[k];
        int j, sh = 0;
        for (j = t->n - 1; j >= 0 && j >= t->n - 8; j--)      /* 影と本体は続けて描かれる */
            if (t->g[j] == g && abs(t->x[j] - x) <= 2 && abs(t->y[j] - y) <= 2 && (t->x[j] != x || t->y[j] != y)) { t->sh[j] = 1; break; }   /* 先に描いた方が下（影） */
        t->x[t->n] = (int16_t)x; t->y[t->n] = (int16_t)y; t->g[t->n] = (uint16_t)g; t->sh[t->n] = (uint8_t)sh; t->n++;
    }
    g_tg[k].last = g_tgf;
}
/* (ox, oy) に絵の字が並んでいるか: 全角の字を最大 12 個確かめ、need 個以上かつ 3/4 以上が合えば 1 */
static int tg_score(const tgrp_t *t, int ox, int oy, int need)
{
    int i, ok = 0, tried = 0;
    for (i = 0; i < t->n && tried < 12; i++) {
        int g = t->g[i];
        if ((g_gl[g].kin & HALF_KIN) || t->sh[i]) continue;
        tried++;
        if (test_glyph(ox + t->x[i], oy + t->y[i], glyph_bm(g), 0, 3)) ok++;
        else if (tried - ok > tried / 4 + 1) return 0;
    }
    return tried && ok >= need && ok * 4 >= tried * 3;
}
static void tg_frame(void)
{
    int i, j;
    g_tgf++;
    for (i = 0; i < TG_N; i++) {
        tgrp_t *t = &g_tg[i];
        int a = -1, best = 0, x, y, found = 0, need = 0;
        if (!t->n) continue;
        if (g_tgf - t->born > 600) { t->n = 0; continue; }          /* 見つからないまま（画面に出ない絵） */
        if (g_tgf - t->last < 1) continue;                          /* まだ描いている */
        for (j = 0; j < t->n; j++) {                                /* 手がかり: 点の多い全角の字 */
            int g = t->g[j], on = 0, r;
            if ((g_gl[g].kin & HALF_KIN) || t->sh[j]) continue;
            need++;
            if (j >= 40) continue;
            for (r = 0; r < 8; r++) { uint8_t b = g_gl[g].m[r]; while (b) { on += b & 1; b >>= 1; } }
            if (on > best) { best = on; a = j; }
        }
        if (a < 0) { t->n = 0; continue; }                          /* 全角が無い（英字だけ）: 探さない */
        if (need > 3) need = 3;
        if (t->ox > -9999 && tg_score(t, t->ox, t->oy, need)) found = 1;
        if (!found) {
            uint32_t sg = tg_sig(t);
            for (j = 0; j < g_tc_n && !found; j++)
                if (g_tc_sig[j] == sg && tg_score(t, g_tc_x[j], g_tc_y[j], need)) { t->ox = g_tc_x[j]; t->oy = g_tc_y[j]; found = 1; }
        }
        if (!found) {                                               /* 同じ並びの絵をもう探している: そちらが見つかれば位置を覚えるので待つ */
            uint32_t sg = tg_sig(t);
            int o;
            for (o = 0; o < i; o++) if (g_tg[o].n && g_tg[o].h != t->h && tg_sig(&g_tg[o]) == sg) break;
            if (o < i) continue;
        }
        if (!found && ((g_tgf - t->born) % 4) == 0) {               /* 全面を探すのは 4 コマに 1 回 */
            const uint8_t *bm = glyph_bm(t->g[a]);
            for (y = 0; y <= SH - 8 && !found; y++)
                for (x = 0; x <= SW - 8; x++) {
                    if (!test_glyph(x, y, bm, 0, 3)) continue;
                    if (tg_score(t, x - t->x[a], y - t->y[a], need)) { t->ox = x - t->x[a]; t->oy = y - t->y[a]; found = 1; break; }
                }
        }
#ifdef QF_TEST
        if (found || g_tgf - t->born == 599) dbg("tg h %u n %d found %d at %d,%d first %d,%d age %d\n", t->h, t->n, found, t->ox, t->oy, t->x[0], t->y[0], g_tgf - t->born);
#endif
        if (found) {
            uint32_t sg = tg_sig(t);
            int c;
            for (c = 0; c < g_tc_n; c++) if (g_tc_sig[c] == sg && g_tc_x[c] == t->ox && g_tc_y[c] == t->oy) break;
            if (c == g_tc_n) {
                c = g_tc_n < TG_C ? g_tc_n++ : (int)(g_tgf % TG_C);
                g_tc_sig[c] = sg; g_tc_x[c] = (int16_t)t->ox; g_tc_y[c] = (int16_t)t->oy;
            }
            for (j = 0; j < t->n; j++) rec_add(t->ox + t->x[j], t->oy + t->y[j], t->g[j]);
            t->n = 0;
        }
    }
}

static uint32_t __cdecl cb_char32(void)
{
    uint32_t ds = PHYS_DS, ss = PHYS_SS;
    uint32_t eip = REG32(8), obj = REG32(6), font = REG32(2);
    uint32_t c = rb(ss + REG32(5) + 0x18);
    uint32_t lo = rd(ds + obj + 0x4c);
    int16_t go;
    REG32(0) = c;
    if ((int32_t)c < (int32_t)lo || c > 255) { REG32(8) = eip + g_dc_skip; return 0; }
    go = (int16_t)rw(ds + font + 6 + 2 * c);
#ifdef QF_TEST
    drawn_add((uint8_t)c, (int16_t)rw(ds + obj + 0x44), (int16_t)rw(ds + obj + 0x46), rb(ds + font + go));
#endif
    if (IS_LEAD(c)) g_lead = (uint8_t)c;
    else if (IS_TRAIL(c)) {
        int g = glyph_of(g_lead ? g_lead : 0x80, (uint8_t)c), r;
        if (g >= 0) { for (r = 0; r < 8; r++) wb(ds + font + go + 2 + r, g_gl[g].m[r]);
                      tg_add(rw(ds + obj + 0x4a), (int16_t)rw(ds + obj + 0x44), (int16_t)rw(ds + obj + 0x46), g); }
        g_lead = 0;
    } else {
        g_lead = 0;
        if (c >= 0x21 && c < 0x7f && g_code2g[c]) tg_add(rw(ds + obj + 0x4a), (int16_t)rw(ds + obj + 0x44), (int16_t)rw(ds + obj + 0x46), g_code2g[c] - 1);
    }
    REG32(3) = font + 6;                 /* lea ebx,[edx+6] */
    REG32(0) = (uint32_t)(int32_t)go;    /* movsx eax,word [ebx+eax*2] */
    REG32(2) = font + (int32_t)go;       /* add edx,eax */
    REG32(8) = eip + 27;
    return 0;
}

/* ---- 折り返し */
static uint32_t txt32(uint32_t ds, uint32_t obj)
{
    int16_t h = (int16_t)rw(ds + obj + 0x0e);
    uint32_t tab = rd(ds + g_v_htab_rt);
    return rd(ds + rd(ds + tab + 8) + (uint32_t)(int32_t)h * 32 + 4);
}
static int width32(uint32_t ds, uint32_t obj, uint32_t s, int cnt, uint16_t fn)
{
    const fontw_t *f = font_w(fn);
    int w = 0;
    while (cnt > 0) {
        uint8_t c = rb(ds + s);
        s++; cnt--;
        if (c == '|' && cnt > 0) {
            uint8_t d = rb(ds + s);
            if (d == 'f') {
                uint16_t n = 0;
                int any = 0;
                s++; cnt--;
                while (cnt > 0) {
                    uint8_t e = rb(ds + s);
                    if (e >= '0' && e <= '9') { n = (uint16_t)(n * 10 + (e - '0')); any = 1; s++; cnt--; continue; }
                    break;
                }
                if (any) f = font_w(n);
            }
            while (cnt > 0 && rb(ds + s) != '|') { s++; cnt--; }
            if (cnt > 0) { s++; cnt--; }
            continue;
        }
        w += f ? f->w[c] : rb(ds + obj + 0x54 + c);
    }
    return w;
}
static int jp_kin32(uint32_t a)
{
    uint8_t c = rb(a), t = rb(a + 1);
    int g;
    if (!IS_LEAD(c) || !IS_TRAIL(t)) return 0;
    g = glyph_of(c, t);
    return g >= 0 ? g_gl[g].kin : 0;
}
static int break_before32(uint32_t a, uint32_t s, uint32_t start)
{
    uint8_t c = rb(a + s), p, pp;
    if (s <= start + 1) return 0;
    p = rb(a + s - 1);
    pp = rb(a + s - 2);
    if (IS_LEAD(c)) {
        if (jp_kin32(a + s) & 1) return 0;
        if (IS_TRAIL(p) && IS_LEAD(pp)) return !(jp_kin32(a + s - 2) & 2);
        if (p > 0x20 && p < 0x7f) return p != '(' && p != '"' && p != '\'' && p != '[';
        return 0;
    }
    if (c > 0x20 && c < 0x7f && IS_TRAIL(p) && IS_LEAD(pp)) {
        if (c == '.' || c == ',' || c == '!' || c == '?' || c == ')' || c == ':' || c == ';' || c == '"' || c == '\'' || c == ']') return 0;
        return !(jp_kin32(a + s - 2) & 2);
    }
    return 0;
}
/* GetLongest(文字の物, int *位置, 幅): 1 行に入る字数を返し、*位置 を次の行の頭へ進める */
static uint32_t __cdecl cb_longest32(void)
{
    uint32_t ds = PHYS_DS, ss = PHYS_SS, sp = REG32(4);
    uint32_t obj, pidx;
    if (!g_v_htab_rt) { g_v_htab_rt = rd(PHYS_CS + REG32(8) - 4 + 0x24); dbg("GL32 htab var %08x\n", g_v_htab_rt); }   /* 読み込み後（再配置済み）のコードから、ハンドル表の変数の番地 */
    obj = rd(ss + sp + 4); pidx = rd(ss + sp + 8);
    int maxw = (int32_t)rd(ss + sp + 12);
    uint16_t fn = rw(ds + obj + 0x24);
    uint32_t a = ds + txt32(ds, obj);       /* 文字の頭（線形） */
    uint32_t start = rd(ds + pidx), s = start, last = start;
    int count = 0, brk = 0, ret;
#define W(n) width32(ds, obj, txt32(ds, obj) + start, (n), fn)
    for (;;) {
        uint8_t c = rb(a + s);
        if (c == 0x0d || c == 0x0a) {
            if (c == 0x0d && rb(a + s + 1) == 0x0a) s++;
            else if (c == 0x0a && rb(a + s + 1) == 0x0d && rb(a + s + 2) != 0x0a) s++;
            if (brk && W(count) > maxw) { wd(ds + pidx, last); ret = brk; }
            else { wd(ds + pidx, s + 1); ret = count; }
            break;
        }
        if (c == 0) {
            if (brk && W(count) > maxw) { wd(ds + pidx, last); ret = brk; }
            else { wd(ds + pidx, s); ret = count; }
            break;
        }
        if (c == ' ') {
            if (W(count) > maxw) {
                uint32_t q = last;
                while (rb(a + q) == ' ') q++;
                wd(ds + pidx, q);
                ret = brk;
                break;
            }
            last = s + 1;
            brk = count;
        } else if (count > 0 && break_before32(a, s, start)) {
            if (brk && W(count) > maxw) { wd(ds + pidx, last); ret = brk; break; }
            last = s;
            brk = count;
        }
        count++; s++;
        if (!brk && W(count) > maxw) {
            count--;
            if (count > 0 && IS_LEAD(rb(a + start + count - 1))) count--;
            if (count <= 0) count = 1;
            wd(ds + pidx, start + count);
            ret = count;
            break;
        }
    }
#undef W
#ifdef QF_TEST
    {   static int nlog; uint32_t np = rd(ds + pidx);
        if (np <= start && nlog < 40) { char t[48]; int i; for (i = 0; i < 40 && rb(a + start + i); i++) t[i] = (char)rb(a + start + i); t[i] = 0; nlog++;
            dbg("GL32 stuck start %u ret %d np %u maxw %d c0 %02x '%s'\n", start, ret, np, maxw, rb(a + start), t); }
    }
#endif
    REG32(0) = (uint32_t)ret;
    REG32(8) = rd(ss + sp);                  /* ret */
    REG32(4) = sp + 4;
    return 0;
}

/* SCI32 のインタプリタ（QG4 の SIERRA.EXE）。LE のコードはファイルにそのまま入っている。成功で 1 */
static int patch_interp32(uint8_t *b, uint32_t n)
{
    /* movzx eax,byte [ebp+18]; cmp eax,[esi+50]; jge 抜け; cmp eax,[esi+4c]; jl 抜け; lea ebx,[edx+6]; movsx eax,word [ebx+eax*2]; add edx,eax; movzx eax,byte [edx+1] */
    PAT(P_DC[]) = {0x0f,0xb6,0x45,0x18,0x3b,0x46,0x50,0x0f,0x8d,-1,-1,-1,-1,0x3b,0x46,0x4c,0x0f,0x8c,-1,-1,-1,-1,
                   0x8d,0x5a,0x06,0x0f,0xbf,0x04,0x43,0x01,0xc2,0x0f,0xb6,0x42,0x01};
    /* GetLongest の頭 … mov eax,[ハンドル表] */
    PAT(P_GL32[]) = {0x53,0x56,0x57,0x55,0x83,0xec,0x24,0x8b,0x74,0x24,0x3c,0x8b,0x5c,0x24,0x38,0x31,0xff,0x8b,0x06,
                     0x89,0x7c,0x24,0x1c,0x89,0x04,0x24,0x8d,0x43,0x0e,0x66,0x8b,0x10,0x0f,0xbf,0xea,0xa1};
    int k, g, i;
    int32_t rel;
    if (n < 0x400 || b[0] != 'M' || b[1] != 'Z' || !pick_callbacks()) return 0;
    k = find_pat(b, n, P_DC, sizeof P_DC / 2, 0, n);
    g = find_pat(b, n, P_GL32, sizeof P_GL32 / 2, 0, n);
    if (k < 0 || g < 0) { dbg("interp32: pattern not found %d %d\n", k, g); return 0; }
    rel = *(const int32_t*)(b + k + 9);
    g_dc_skip = (uint32_t)(13 + rel - 4);
    g_v_htab = *(const uint32_t*)(b + g + 0x24);
    put_cb(b + k, CB_CHAR);
    for (i = 4; i < 31; i++) b[k + i] = 0x90;
    put_cb(b + g, CB_LONGEST);
    g_sci32 = 1;
    g_hi_pre = tg_frame;
    dbg("interp32: drawchar hook %x (skip +%x) getlongest %x htab %08x\n", k, g_dc_skip, g, g_v_htab);
    return 1;
}
