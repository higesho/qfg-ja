/* ------------------------------------------------------------ 16 ドット表示（qfg_jp.c から #include する）
 * DOSBox が 2 倍以上に拡大した画面に、日本語の字を東雲 12 ドットで描き直す。
 *  - ゲームの画面には今までどおり美咲 8 ドットの字を描き（字の並びや幅は変えない）、描いた位置と字を覚えておく
 *  - 1 コマごと（GFX_EndUpdate の直前）に、覚えた位置に同じ形の字がまだあるかを、拡大前の画面
 *    （DOSBox の scalerSourceCache。色の番号）で確かめる。あれば 8 ドットの字の点を周りの地の色で消し、
 *    12 ドットの字を同じ色で描く
 *  - 拡大は毎コマ全部やり直させる（render.scale.clearCache）。前のコマで描いた字が残らないように
 *  - 字の大きさ: 2 倍では 12 ドットをそのまま、3 倍では 12 ドットの点を 2x2 にして描く（8 ドットの枠 = 出力で 16 / 24 ドット）
 *  - 縦横比の補正（aspect=true で出力の行を足す方式）は Scaler_Aspect（拡大前の 1 行が出力の何行か）で位置を合わせる
 *  - 消し方: normal はそのまま地の色、なめらかにする拡大（advmame / hq / sai など）は周りの点も元の色で塗り直す、
 *    走査線の模様がある拡大（tv / rgb / scan）は近くの地の点の出力をそのまま写す
 * 拡大前が 8 ビット、出力が 32 ビット、拡大が 2 倍以上のときだけ働く。ほかの設定では 8 ドットの字のまま */
#define SW 320
#define SH 200
#define NREC 4
/* DOSBox の番地は dbx.inc（型で探したもの）。0.74 には縦横比の表（Scaler_Aspect）を使う形が無いので、
 * 出力の行数がちょうど 200 x 倍率のときだけ描き直す（縦横比の補正は overlay / opengl の表示のときだけ使える。dl_jp.c の conf の写しを参照） */
static int g_hires;
static volatile int g_pk_want;                /* 命令の選択窓を開く（pick.inc） */
static volatile uint32_t g_pk_ds;
static void pk_modal(void);
static void pk_drawn(uint8_t c);
typedef uint32_t (__cdecl *gstart_t)(uint8_t **, uint32_t *);
typedef void (__cdecl *gend_t)(const uint16_t *);
static gstart_t real_gstart;
static gend_t real_gend;
static uint8_t *g_fbuf;
static uint32_t g_fpitch;
static uint16_t g_rec[SW * SH][NREC];        /* 位置ごとに最近描いた字（字形の番号 + 1） */
static uint16_t g_act[SW * SH];
static uint8_t g_isact[SW * SH];
static int g_nact;
static uint8_t g_F[SH][SW];
static const uint32_t *g_lut;
static uint8_t g_claim[SH][SW];
typedef struct { int16_t x, y; uint16_t g; } vis_t;
#define MAXVIS 12000
static vis_t g_vis[MAXVIS];
static int g_nvis;
static uint8_t g_rowc[MAXVIS][8];
static uint8_t g_dith[MAXVIS];        /* 0 ふつう, 1 + 字の色: 無効のボタンなどで市松に間引いて描かれた字 */
static int g_dither_draw;
/* このコマの出力の形 */
static int g_S;                              /* 倍率（2 / 3） */
static int g_K;                              /* 12 ドットの字の 1 点の大きさ（2 倍で 1、3 倍で 2） */
static int g_op;
static int g_oy[SH + 1];                     /* 拡大前の行 y の出力の最初の行 */
static int16_t g_srow[SH * 4];               /* 出力の行 → 拡大前の行 */
#ifdef QF_TEST
static int g_nohi;
#endif

static void (*g_hi_pre)(void);              /* 1 コマごと、字を探す前に呼ぶ（QG4: 文字の絵の位置を探して rec_add する。sci32.inc） */
static void rec_add(int x, int y, uint32_t g)
{
    int p, i;
    uint16_t v, *e;
    if (!g_hires || x < 0 || y < 0 || x >= SW || y >= SH) return;
    p = y * SW + x;
    v = (uint16_t)(g + 1);
    e = g_rec[p];
    for (i = 0; i < NREC - 1; i++) if (e[i] == v) break;
    for (; i > 0; i--) e[i] = e[i - 1];
    e[0] = v;
    if (!g_isact[p]) { g_isact[p] = 1; g_act[g_nact++] = (uint16_t)p; }
}
static const uint8_t *glyph_bm(int g) { return g_gl[g].m; }
static const uint16_t *glyph16(int g) { return g_gl[g].s; }
static __inline int bm_on(const uint8_t *bm, int c, int r)
{
    return c >= 0 && c < 8 && r >= 0 && r < 8 && (bm[r] & (0x80 >> c));
}
/* (x, y) に bm の字があるか（字の点が行ごとに 1 色で、まわりの点がほとんどその色でない）。
 * pass 1 は、上に重なった字の点（g_claim）を除いて確かめる */
static int test_glyph(int x, int y, const uint8_t *bm, int pass, int min_on)
{
    static const int DX[4] = {-1, 1, 0, 0}, DY[4] = {0, 0, -1, 1};
    int r, c, k, on = 0, adj = 0, leak = 0, bgc = -1, mixed = 0;
    for (r = 0; r < 8; r++) {
        uint8_t b = bm[r], C = 0;
        int have = 0, yy = y + r;
        if (!b) continue;
        if (yy >= SH) return 0;
        for (c = 0; c < 8; c++) {
            int xx = x + c;
            uint8_t v;
            if (!(b & (0x80 >> c))) continue;
            if (xx >= SW) return 0;
            if (pass && g_claim[yy][xx]) continue;
            v = g_F[yy][xx];
            if (!have) { C = v; have = 1; } else if (v != C) return 0;
            on++;
            for (k = 0; k < 4; k++) {
                int nx = xx + DX[k], ny = yy + DY[k];
                if (nx < 0 || ny < 0 || nx >= SW || ny >= SH) continue;
                if (bm_on(bm, c + DX[k], r + DY[k])) continue;
                if (pass && g_claim[ny][nx]) continue;
                adj++;
                if (g_F[ny][nx] == C) leak++;
                if (bgc < 0) bgc = g_F[ny][nx]; else if (g_F[ny][nx] != bgc) mixed = 1;
            }
        }
    }
    /* 点の少ない全角の字（、。など）は絵の模様と間違えやすいので、まわりがすべて同じ地の色のときだけ */
    if (min_on >= 3 && on < 5 && (mixed || leak)) return 0;      /* 全角だけ（半角の / などは地がまだらでもよい） */
    return on >= min_on && adj > 0 && leak * 4 <= adj;
}
/* 市松に間引いた字: 字の点のうち片方の偶奇の点が字の色 C、もう片方が地の色 B（C != B）、
 * 字の外の隣の点はほとんど C でない。見つかれば C + 1 を返す */
static int test_glyph_dither(int x, int y, const uint8_t *bm)
{
    static const int DX[4] = {-1, 1, 0, 0}, DY[4] = {0, 0, -1, 1};
    int r, c, k, cnt[2] = {0, 0}, have[2] = {0, 0}, adj = 0, leak = 0, p, C;
    uint8_t col[2] = {0, 0};
    for (r = 0; r < 8; r++)
        for (c = 0; c < 8; c++) {
            int xx = x + c, yy = y + r;
            uint8_t v;
            if (!(bm[r] & (0x80 >> c))) continue;
            if (xx >= SW || yy >= SH) return 0;
            p = (xx + yy) & 1;
            v = g_F[yy][xx];
            if (!have[p]) { col[p] = v; have[p] = 1; } else if (v != col[p]) return 0;
            cnt[p]++;
        }
    if (cnt[0] < 3 || cnt[1] < 3 || col[0] == col[1]) return 0;
    /* 字の色は、字の外の隣の点に少ないほう */
    {
        int n0 = 0, n1 = 0;
        for (r = 0; r < 8; r++)
            for (c = 0; c < 8; c++) {
                if (!(bm[r] & (0x80 >> c))) continue;
                for (k = 0; k < 4; k++) {
                    int nx = x + c + DX[k], ny = y + r + DY[k];
                    if (nx < 0 || ny < 0 || nx >= SW || ny >= SH || bm_on(bm, c + DX[k], r + DY[k])) continue;
                    adj++;
                    if (g_F[ny][nx] == col[0]) n0++;
                    if (g_F[ny][nx] == col[1]) n1++;
                }
            }
        C = n0 <= n1 ? col[0] : col[1];
        leak = n0 <= n1 ? n0 : n1;
        /* 間引いた側の色（地の色）は、字の外の隣の点の 6 割以上 */
        if ((n0 <= n1 ? n1 : n0) * 10 < adj * 6) return 0;
    }
    return adj > 0 && leak * 4 <= adj ? C + 1 : 0;
}
static void claim_at(int x, int y, const uint8_t *bm, uint8_t val, int only_free)
{
    int r, c;
    for (r = 0; r < 8; r++)
        for (c = 0; c < 8; c++)
            if ((bm[r] & (0x80 >> c)) && x + c >= 0 && y + r >= 0 && x + c < SW && y + r < SH &&
                (!only_free || !g_claim[y + r][x + c])) g_claim[y + r][x + c] = val;
}
/* 拡大前の点 (x, y) の出力の範囲を v で塗る */
static void put_blk(uint32_t *o, uint32_t pitch4, int x, int y, uint32_t v)
{
    int Y, X;
    for (Y = g_oy[y]; Y < g_oy[y + 1]; Y++) {
        uint32_t *p = o + Y * pitch4 + x * g_S;
        for (X = 0; X < g_S; X++) p[X] = v;
    }
}
/* 拡大前の点 (sx, sy) の出力を (x, y) の出力へ写す（走査線の模様ごと） */
static void copy_blk(uint32_t *o, uint32_t pitch4, int x, int y, int sx, int sy)
{
    int n = g_oy[y + 1] - g_oy[y], m = g_oy[sy + 1] - g_oy[sy], k;
    for (k = 0; k < n; k++) {
        const uint32_t *s = o + (g_oy[sy] + (k < m ? k : m - 1)) * pitch4 + sx * g_S;
        memcpy(o + (g_oy[y] + k) * pitch4 + x * g_S, s, 4 * g_S);
    }
}
/* 字の点 (x, y) の下の地の点: 同じ行の近い点、無ければ上下の点（どれも字の点でないもの） */
static int find_bg(int x, int y, int *bx, int *by)
{
    int d;
    for (d = 1; d <= 8; d++) {
        if (x - d >= 0 && !g_claim[y][x - d]) { *bx = x - d; *by = y; return 1; }
        if (x + d < SW && !g_claim[y][x + d]) { *bx = x + d; *by = y; return 1; }
    }
    for (d = 1; d <= 3; d++) {
        if (y - d >= 0 && !g_claim[y - d][x]) { *bx = x; *by = y - d; return 1; }
        if (y + d < SH && !g_claim[y + d][x]) { *bx = x; *by = y + d; return 1; }
    }
    return 0;
}
static void erase_px(uint32_t *o, uint32_t pitch4, int x, int y)
{
    int bx, by, dx, dy;
    if (!find_bg(x, y, &bx, &by)) return;
    if (g_op >= 7) { copy_blk(o, pitch4, x, y, bx, by); return; }
    put_blk(o, pitch4, x, y, g_lut[g_F[by][bx]]);
    if (g_op == 0) return;
    /* なめらかにする拡大では周りの点にも字の色が混ざるので、周りの点も元の色で塗り直す */
    for (dy = -1; dy <= 1; dy++)
        for (dx = -1; dx <= 1; dx++) {
            int X = x + dx, Y = y + dy;
            if (X < 0 || Y < 0 || X >= SW || Y >= SH || g_claim[Y][X]) continue;
            put_blk(o, pitch4, X, Y, g_lut[g_F[Y][X]]);
        }
}
static void erase_at(uint32_t *o, uint32_t pitch4, int x, int y, const uint8_t *bm)
{
    int r, c;
    for (r = 0; r < 8; r++)
        for (c = 0; c < 8; c++)
            if ((bm[r] & (0x80 >> c)) && x + c >= 0 && y + r >= 0 && x + c < SW && y + r < SH) erase_px(o, pitch4, x + c, y + r);
}
static void row_colours(int x, int y, const uint8_t *bm, uint8_t *rowc)
{
    int r, c, d, have[8] = {0};
    for (r = 0; r < 8; r++)
        for (c = 0; c < 8; c++)
            if ((bm[r] & (0x80 >> c)) && y + r < SH && x + c < SW) { rowc[r] = g_F[y + r][x + c]; have[r] = 1; break; }
    for (r = 0; r < 8; r++) {
        if (have[r]) continue;
        rowc[r] = 0;
        for (d = 1; d < 8; d++) {
            if (r - d >= 0 && have[r - d]) { rowc[r] = rowc[r - d]; break; }
            if (r + d < 8 && have[r + d]) { rowc[r] = rowc[r + d]; break; }
        }
    }
}
/* 走査線の模様がある拡大（tv / rgb / scan）: 出力の行ごとの模様（出力の値 / 色の値、256 = そのまま）を、
 * 字を消したり描いたりする前に、同じ行の明るい地の点（字の点でない点）から求めておく */
static uint16_t g_scanpat[SH * 4][3][3];         /* [出力の行][横の位置 % S][色の成分] */
static void learn_patterns(const uint32_t *o, uint32_t pitch4)
{
    int yy, H = g_oy[SH];
    for (yy = 0; yy < H; yy++) {
        int sy = g_srow[yy], x, bx = -1, bv = 47, dx, ch;
        for (x = 0; x < SW; x++) {      /* いちばん明るい成分が大きい点 */
            uint32_t c;
            int m;
            if (g_claim[sy][x]) continue;
            c = g_lut[g_F[sy][x]];
            m = (int)(c & 0xff);
            if ((int)((c >> 8) & 0xff) > m) m = (int)((c >> 8) & 0xff);
            if ((int)((c >> 16) & 0xff) > m) m = (int)((c >> 16) & 0xff);
            if (m > bv) { bv = m; bx = x; if (m >= 160) break; }
        }
        for (dx = 0; dx < g_S; dx++) {
            uint32_t c = bx >= 0 ? g_lut[g_F[sy][bx]] : 0, v = bx >= 0 ? o[yy * pitch4 + bx * g_S + dx] : 0;
            int best = -1, bc = 0, r[3];
            for (ch = 0; ch < 3; ch++) {
                int cc = (c >> (8 * ch)) & 0xff, vv = (v >> (8 * ch)) & 0xff;
                r[ch] = cc >= 24 ? vv * 256 / cc : -1;
                if (cc > bc) { bc = cc; best = ch; }
            }
            for (ch = 0; ch < 3; ch++) {
                if (r[ch] < 0) r[ch] = best >= 0 && r[best] >= 0 ? r[best] : 256;
                g_scanpat[yy][dx][ch] = (uint16_t)(r[ch] > 512 ? 512 : r[ch] < 160 ? 160 : r[ch]);   /* 暗い走査線でも字が読めるように 6 割より暗くしない */
            }
        }
    }
}
static __inline uint32_t apply_pattern(uint32_t c, int yy, int dx)
{
    uint32_t out = c & 0xff000000u;
    int ch;
    for (ch = 0; ch < 3; ch++) {
        int v = (int)((c >> (8 * ch)) & 0xff) * g_scanpat[yy][dx][ch] / 256;
        out |= (uint32_t)(v > 255 ? 255 : v) << (8 * ch);
    }
    return out;
}
/* 16 ドットの字を、拡大前の (x, y) にある 8 ドットの枠（半角は 4 ドット）の真ん中に描く（dx, dy = 出力の点でずらす）。
 * 色は行ごと（rowc は拡大前の 8 行の色、NULL なら col 1 色） */
static void draw16(uint32_t *o, uint32_t pitch4, int x, int y, int dx, int dy, const uint16_t *h, const uint8_t *rowc, uint8_t col, int half)
{
    int K = g_K, R, X, a, b, y8 = y + 8 > SH ? SH : y + 8, gw = half ? 8 : 16;
    int ox = x * g_S + ((half ? ASCW : JPW) * g_S - gw * K) / 2 + dx;
    int oy = g_oy[y] + (g_oy[y8] - g_oy[y] - 16 * K) / 2 + dy;
    int W = SW * g_S, H = g_oy[SH];
    for (R = 0; R < 16; R++) {
        uint16_t bits = h[R];
        uint32_t cv;
        int gr = R / 2;
        if (!bits) continue;
        cv = g_lut[rowc ? rowc[gr] : col];
        for (X = 0; X < gw; X++) {
            if (!(bits & (0x8000 >> X))) continue;
            for (b = 0; b < K; b++) {
                int yy = oy + R * K + b;
                uint32_t *line;
                if (yy < 0 || yy >= H) continue;
                line = o + yy * pitch4;
                for (a = 0; a < K; a++) {
                    int xx = ox + X * K + a;
                    if (g_dither_draw && ((X + R) & 1)) continue;
                    if (xx >= 0 && xx < W) line[xx] = g_op >= 7 ? apply_pattern(cv, yy, xx % g_S) : cv;
                }
            }
        }
    }
}
/* 影・縁取り: 同じ字が 1 点ずれた所（8 方向）にも描かれていて、上の字に隠れていない点が 1 色なら、その字の影 */
typedef struct { uint16_t vi; int8_t dx, dy; uint8_t col; } shadow_t;
#define MAXSH 24000
static shadow_t g_sh[MAXSH];
static int g_nsh;
static uint8_t g_nsh_of[MAXVIS];
static __inline int is_halfg(int g) { return (g_gl[g].kin & HALF_KIN) != 0; }
static int rec_has(int x, int y, uint16_t v)
{
    int p, k;
    if (x < 0 || y < 0 || x >= SW || y >= SH) return 0;
    p = y * SW + x;
    for (k = 0; k < NREC; k++) if (g_rec[p][k] == v) return 1;
    return 0;
}
static void hires_frame(uint32_t *o, uint32_t pitch4)
{
    int i, k, x, y;
    memcpy(g_F, (const void*)(uintptr_t)A_SRCCACHE, sizeof g_F);
    g_lut = (const uint32_t*)(uintptr_t)A_LUT;
    if (g_hi_pre) g_hi_pre();
    g_nvis = 0;
    for (i = 0; i < g_nact; i++) {
        int p = g_act[i];
        x = p % SW; y = p / SW;
        for (k = 0; k < NREC && g_rec[p][k]; k++) {
            int g = g_rec[p][k] - 1;
            if (test_glyph(x, y, glyph_bm(g), 0, (g_gl[g].kin & HALF_KIN) ? 1 : 3)) {
                if (g_nvis < MAXVIS) { g_vis[g_nvis].x = (int16_t)x; g_vis[g_nvis].y = (int16_t)y; g_vis[g_nvis].g = (uint16_t)g; g_dith[g_nvis] = 0; g_nvis++; }
                break;
            }
            if (!(g_gl[g].kin & HALF_KIN) && glyph16(g)) {
                int d = test_glyph_dither(x, y, glyph_bm(g));
                if (d && g_nvis < MAXVIS) { g_vis[g_nvis].x = (int16_t)x; g_vis[g_nvis].y = (int16_t)y; g_vis[g_nvis].g = (uint16_t)g; g_dith[g_nvis] = (uint8_t)d; g_nvis++; break; }
            }
        }
    }
#ifdef QF_TEST
    {   /* vis.req: このコマの字の候補と判定を log に書く */
        char rq[MAX_PATH];
        wsprintfA(rq, "%s\\vis.req", g_tdir);
        if (GetFileAttributesA(rq) != INVALID_FILE_ATTRIBUTES) {
            DeleteFileA(rq);
            for (i = 0; i < g_nact; i++) {
                int p = g_act[i], g = g_rec[p][0] - 1, v;
                if (g < 0) continue;
                for (v = 0; v < g_nvis; v++) if (g_vis[v].x == p % SW && g_vis[v].y == p / SW) break;
                dbg("vis %d,%d g %d rec %d %d %d %d -> %s\n", p % SW, p / SW, g, g_rec[p][0], g_rec[p][1], g_rec[p][2], g_rec[p][3], v < g_nvis ? "ok" : "NO");
            }
        }
    }
#endif
    for (i = 0; i < g_nvis; i++) claim_at(g_vis[i].x, g_vis[i].y, glyph_bm(g_vis[i].g), 1, 0);
    /* 影・縁取り */
    g_nsh = 0;
    for (i = 0; i < g_nvis; i++) {
        const vis_t *g = &g_vis[i];
        const uint8_t *bm = glyph_bm(g->g);
        uint16_t v = (uint16_t)(g->g + 1);
        int dx, dy, r, c, cnt = 0, mainc = -1;
        for (r = 0; r < 8 && mainc < 0; r++)
            for (c = 0; c < 8; c++)
                if ((bm[r] & (0x80 >> c)) && g->y + r < SH && g->x + c < SW) { mainc = g_F[g->y + r][g->x + c]; break; }
        for (dy = -1; dy <= 1; dy++)
            for (dx = -1; dx <= 1; dx++) {
                int s = -1, ok = 1, n = 0;
                if (g_dith[i] || (!dx && !dy) || !rec_has(g->x + dx, g->y + dy, v) || g_nsh >= MAXSH) continue;
                for (r = 0; r < 8 && ok; r++)
                    for (c = 0; c < 8; c++) {
                        int X = g->x + c + dx, Y = g->y + r + dy;
                        if (!(bm[r] & (0x80 >> c)) || X < 0 || Y < 0 || X >= SW || Y >= SH) continue;
                        if (g_claim[Y][X] == 1) continue;
                        if (s < 0) s = g_F[Y][X];
                        else if (g_F[Y][X] != s) { ok = 0; break; }
                        n++;
                    }
                if (!ok || n < 2 || s == mainc) continue;
                g_sh[g_nsh].vi = (uint16_t)i; g_sh[g_nsh].dx = (int8_t)dx; g_sh[g_nsh].dy = (int8_t)dy; g_sh[g_nsh].col = (uint8_t)s;
                g_nsh++; cnt++;
            }
        g_nsh_of[i] = (uint8_t)cnt;
    }
    for (i = 0; i < g_nsh; i++) {
        const vis_t *g = &g_vis[g_sh[i].vi];
        claim_at(g->x + g_sh[i].dx, g->y + g_sh[i].dy, glyph_bm(g->g), 2, 1);
    }
    for (i = 0; i < g_nvis; i++) row_colours(g_vis[i].x, g_vis[i].y, glyph_bm(g_vis[i].g), g_rowc[i]);
    if (g_op >= 7 && g_nvis) learn_patterns(o, pitch4);
    /* 8 ドットの字を地の色で消す（12 ドットの字形があるものだけ） */
    for (i = 0; i < g_nvis; i++)
        if (glyph16(g_vis[i].g)) erase_at(o, pitch4, g_vis[i].x, g_vis[i].y, glyph_bm(g_vis[i].g));
    for (i = 0; i < g_nsh; i++) {
        const vis_t *g = &g_vis[g_sh[i].vi];
        if (glyph16(g->g)) erase_at(o, pitch4, g->x + g_sh[i].dx, g->y + g_sh[i].dy, glyph_bm(g->g));
    }
    /* 12 ドットの字を描く（影、字の順）。縁取り（影が 3 つ以上）は字の 1 点分、影は 2 点分ずらす */
    for (i = 0; i < g_nsh; i++) {
        const vis_t *g = &g_vis[g_sh[i].vi];
        const uint16_t *h = glyph16(g->g);
        int sc = g_nsh_of[g_sh[i].vi] >= 3 ? g_K : 2 * g_K;
        if (h) draw16(o, pitch4, g->x, g->y, g_sh[i].dx * sc, g_sh[i].dy * sc, h, NULL, g_sh[i].col, is_halfg(g->g));
    }
    for (i = 0; i < g_nvis; i++) {
        const vis_t *g = &g_vis[i];
        const uint16_t *h = glyph16(g->g);
        if (!h) continue;
        if (g_dith[i]) { g_dither_draw = 1; draw16(o, pitch4, g->x, g->y, 0, 0, h, NULL, (uint8_t)(g_dith[i] - 1), 0); g_dither_draw = 0; }
        else draw16(o, pitch4, g->x, g->y, 0, 0, h, g_rowc[i], 0, is_halfg(g->g));
    }
    for (i = 0; i < g_nsh; i++) {
        const vis_t *g = &g_vis[g_sh[i].vi];
        claim_at(g->x + g_sh[i].dx, g->y + g_sh[i].dy, glyph_bm(g->g), 0, 0);
    }
    for (i = 0; i < g_nvis; i++) claim_at(g_vis[i].x, g_vis[i].y, glyph_bm(g_vis[i].g), 0, 0);
}
/* ------------------------------------------------------------ 画像の中の文字（Darklands の方式）
 * 'I' 節: u32 件数, {u16 x, y, w, h; u8 字の色1 最小, 最大, 字の色2 最小, 最大, 字の色3 最小, 最大, 大きさ,
 *          旗（1 左寄せ, 2 太字, 4 網かけの地, 8 字の色 3 の点が 8 以上要る）, 描く色（0 なら字の色1 で多い色）, 0; 型[(w*h+7)/8]; u16 長さ; 本文（\n で改行）}
 * 範囲の中で字の色の点の並びが型とほぼ同じなら、英字を地の色で消して、日本語（東雲 16）を描く */
static void img_glyph(uint32_t *o, uint32_t pitch4, int ox, int oy, int sc, const uint16_t *rows, int gw, uint32_t col)
{
    int R, X, a, b, W = SW * g_S, H = g_oy[SH];
    for (R = 0; R < 16; R++)
        for (X = 0; X < gw; X++) {
            if (!(rows[R] & (0x8000 >> X))) continue;
            for (b = 0; b < sc; b++)
                for (a = 0; a < sc; a++) {
                    int xx = ox + X * sc + a, yy = oy + R * sc + b;
                    if (xx >= 0 && yy >= 0 && xx < W && yy < H) o[yy * pitch4 + xx] = col;
                }
        }
}
static __inline int img_t(int c, const uint8_t *p)
{
    return (c >= p[8] && c <= p[9]) || (c >= p[10] && c <= p[11]) || (c >= p[12] && c <= p[13]);
}
/* 1 行の幅（出力の点） */
static int img_line_w(const uint8_t *t, int n, int sc)
{
    int k, w = 0;
    for (k = 0; k < n && t[k] != '\n'; ) {
        if (t[k] < 0x80) { w += 8 * sc; k++; continue; }
        if (k + 1 < n) { int g = glyph_of(t[k], t[k + 1]); w += (g >= 0 && is_halfg(g) ? 8 : 16) * sc; }
        k += 2;
    }
    return w;
}
static void img_draw(uint32_t *o, uint32_t pitch4)
{
    const uint8_t *p;
    uint32_t n, i;
    int nd = 0, dr[64][4];      /* 描いた範囲: 後の項目が重なれば飛ばす（強調の状態の項目を先に並べる） */
    if (!g_isec) return;
    n = *(const uint32_t*)g_isec;
    p = g_isec + 4;
    for (i = 0; i < n; i++) {
        const uint8_t *e = p;
        int x0 = *(const uint16_t*)p, y0 = *(const uint16_t*)(p + 2), w = *(const uint16_t*)(p + 4), h = *(const uint16_t*)(p + 6);
        int scale = p[14], fl = p[15], nb = (w * h + 7) / 8, x, y, k, on = 0, hit = 0, extra = 0, n3 = 0, cnt[256];
        const uint8_t *m = p + 18;
        uint16_t len = *(const uint16_t*)(m + nb);
        const uint8_t *txt = m + nb + 2;
        p = txt + len;
        if (x0 + w > SW || y0 + h > SH) continue;
        for (k = 0; k < nd; k++) {      /* 半分以上重なる（同じ所の、別の状態の項目） */
            int ix = (x0 + w < dr[k][0] + dr[k][2] ? x0 + w : dr[k][0] + dr[k][2]) - (x0 > dr[k][0] ? x0 : dr[k][0]);
            int iy = (y0 + h < dr[k][1] + dr[k][3] ? y0 + h : dr[k][1] + dr[k][3]) - (y0 > dr[k][1] ? y0 : dr[k][1]);
            if (ix > 0 && iy > 0 && ix * iy * 2 >= w * h) break;
        }
        if (k < nd) continue;
        memset(cnt, 0, sizeof cnt);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                int c = g_F[y0 + y][x0 + x], t = img_t(c, e), b = (m[(y * w + x) >> 3] >> ((y * w + x) & 7)) & 1;
                on += b; hit += b && t; extra += t && !b;
                if (t && c >= e[8] && c <= e[9]) cnt[c]++;
                if (c >= e[12] && c <= e[13]) n3++;
            }
        if (!on || hit * 100 < on * (e[17] ? 95 : 70) || extra * 100 > on * 15) continue;
        if ((e[17] || (fl & 8)) && n3 < 8) continue;     /* 頭の字の色がある項目（強調の状態）や旗 8: 字の色 3 の点（赤い字）が要る */
        if (nd < 64) { dr[nd][0] = x0; dr[nd][1] = y0; dr[nd][2] = w; dr[nd][3] = h; nd++; }
        {
            int first = 1;   /* 英字を消す: 字の色の点を、左右で近い字でない点の色にする */
            int S = g_S, best = e[8], bc = -1, sc, ox, oy, j, nl = 1, lh;
            uint32_t col;
            for (k = e[8]; k <= e[9]; k++) if (cnt[k] > bc) { bc = cnt[k]; best = k; }
            if (e[16]) best = e[16];
            col = g_lut[best] | 0xff000000u;
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    int c = g_F[y0 + y][x0 + x], d;
                    uint32_t bg = 0xff000000u;
                    if (!img_t(c, e)) continue;
                    {   /* 左右それぞれ近い字でない点の色を平均する（まだらの地で明るい点・暗い点が目立たないように） */
                        int dl, dr2, xl = -1, xr = -1;
                        for (dl = 1; dl < 16 && xl < 0; dl++) if (x0 + x - dl >= 0 && !img_t(g_F[y0 + y][x0 + x - dl], e)) xl = x0 + x - dl;
                        for (dr2 = 1; dr2 < 16 && xr < 0; dr2++) if (x0 + x + dr2 < SW && !img_t(g_F[y0 + y][x0 + x + dr2], e)) xr = x0 + x + dr2;
                        /* 色は出力の画面（ビデオメモリで読むのが遅い）でなく、拡大前の画面と色表から */
                        if (g_sci0 || (fl & 4)) {   /* 網かけ（16 色の地、無効のボタンの市松）: 偶奇の同じ、近い字でない点の色をそのまま（網の目を保つ） */
                            int p2 = -1;
                            for (dl = 2; dl < 24 && p2 < 0; dl += 2) {
                                if (x0 + x - dl >= 0 && !img_t(g_F[y0 + y][x0 + x - dl], e)) p2 = x0 + x - dl;
                                else if (x0 + x + dl < SW && !img_t(g_F[y0 + y][x0 + x + dl], e)) p2 = x0 + x + dl;
                            }
                            if (p2 >= 0) { xl = p2; xr = -1; }
                        }
                        if (xl >= 0 && xr >= 0) {
                            uint32_t a1 = g_lut[g_F[y0 + y][xl]], a2 = g_lut[g_F[y0 + y][xr]];
                            bg = 0xff000000u | (((a1 & 0xfefefe) + (a2 & 0xfefefe)) >> 1);
                        } else if (xl >= 0) bg = g_lut[g_F[y0 + y][xl]] | 0xff000000u;
                        else if (xr >= 0) bg = g_lut[g_F[y0 + y][xr]] | 0xff000000u;
                        (void)d;
                    }
                    for (k = g_oy[y0 + y]; k < g_oy[y0 + y + 1]; k++)
                        for (j = 0; j < S; j++) o[k * pitch4 + (x0 + x) * S + j] = bg;
                }
            sc = g_K * scale;
            for (k = 0; k < len; k++) if (txt[k] == '\n') nl++;
            lh = 18 * sc;
            oy = g_oy[y0] + (g_oy[y0 + h] - g_oy[y0] - (nl * lh - 2 * sc)) / 2;
            for (k = 0; k < len; ) {
                int lw = img_line_w(txt + k, len - k, sc);
                ox = (fl & 1) ? x0 * S : x0 * S + (w * S - lw) / 2;
                while (k < len && txt[k] != '\n') {
                    int g, gw;
                    if (txt[k] < 0x80) { k++; ox += 8 * sc; continue; }
                    g = k + 1 < len ? glyph_of(txt[k], txt[k + 1]) : -1;
                    k += 2;
                    if (g < 0) continue;
                    gw = is_halfg(g) ? 8 : 16;
                    {   /* e[17]: 頭の字だけの色（キャラクター作成の選んでいる項目の赤い頭文字） */
                        uint32_t cc = first && e[17] ? (g_lut[e[17]] | 0xff000000u) : col;
                        first = 0;
                        img_glyph(o, pitch4, ox, oy, sc, g_gl[g].s, gw, cc);
                        if (fl & 2) img_glyph(o, pitch4, ox + 1, oy, sc, g_gl[g].s, gw, cc);   /* 太字 */
                    }
                    ox += gw * sc;
                }
                k++;
                oy += lh;
            }
        }
    }
}
static uint32_t __cdecl my_gstart(uint8_t **pix, uint32_t *pitch)
{
    uint32_t r = real_gstart(pix, pitch);
    if (r & 0xff) { g_fbuf = *pix; g_fpitch = *pitch; } else g_fbuf = NULL;
    return r;
}
/* このコマの出力の形を調べる。描き直せる形なら 1 */
static int frame_shape(const uint16_t *changed)
{
    int S = (int)*(const uint32_t*)(uintptr_t)A_SIZE, op = (int)*(const uint32_t*)(uintptr_t)A_OP, y;
    if (!changed || !g_fbuf || (g_fpitch & 3)) return 0;
    if (*(const uint32_t*)(uintptr_t)A_INMODE != 0 || *(const uint32_t*)(uintptr_t)A_OUTMODE != 3 ||
        *(const uint32_t*)(uintptr_t)A_CACHEPITCH != SW) return 0;
    if (S < 2 || S > 3 || op < 0 || op > 9 || g_fpitch < (uint32_t)(SW * S * 4)) return 0;
    if (changed[0] != 0 || changed[1] != SH * S) return 0;
    for (y = 0; y <= SH; y++) g_oy[y] = y * S;
    for (y = 0; y < SH * S; y++) g_srow[y] = (int16_t)(y / S);
    g_S = S;
    g_K = S / 2;
    if (g_K < 1) g_K = 1;
    g_op = op;
    return 1;
}
#ifdef QF_TEST
static double g_timg;
#endif
static void __cdecl my_gend(const uint16_t *changed)
{
    int ok = frame_shape(changed);
#ifdef QF_TEST
    if (g_nohi) ok = 0;
#endif
#ifdef QF_TEST
    static LARGE_INTEGER qf, t0, t1;
    static double tsum, tmax;
    if (!qf.QuadPart) QueryPerformanceFrequency(&qf);
    QueryPerformanceCounter(&t0);
#endif
#ifdef QF_TEST
    if (ok) { LARGE_INTEGER tm; hires_frame((uint32_t*)g_fbuf, g_fpitch / 4); QueryPerformanceCounter(&tm);
              img_draw((uint32_t*)g_fbuf, g_fpitch / 4); QueryPerformanceCounter(&t1);
              g_timg += (double)(t1.QuadPart - tm.QuadPart) * 1000.0 / (double)qf.QuadPart; }
#else
    if (ok) { hires_frame((uint32_t*)g_fbuf, g_fpitch / 4); img_draw((uint32_t*)g_fbuf, g_fpitch / 4); }
#endif
#ifdef QF_TEST
    QueryPerformanceCounter(&t1);
    { double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)qf.QuadPart; tsum += ms; if (ms > tmax) tmax = ms; }
    {   /* tools/win.py glshot: dump.req があれば出力の画面（32 ビット）を out.bin に書く（先頭に幅と高さ） */
        char rq[MAX_PATH], ob[MAX_PATH];
        FILE *f;
        wsprintfA(rq, "%s\\dump.req", g_tdir);
        if (ok && GetFileAttributesA(rq) != INVALID_FILE_ATTRIBUTES) {
            wsprintfA(ob, "%s\\out.bin", g_tdir);
            if ((f = fopen(ob, "wb")) != NULL) {
                int yy, wh[2];
                wh[0] = SW * g_S; wh[1] = g_oy[SH];
                fwrite(wh, 4, 2, f);
                for (yy = 0; yy < wh[1]; yy++) fwrite(g_fbuf + yy * g_fpitch, 4, wh[0], f);
                fclose(f);
            }
            DeleteFileA(rq);
        }
        wsprintfA(rq, "%s\\src.req", g_tdir);      /* 拡大前の画面（色番号 320x200）と色表 */
        if (ok && GetFileAttributesA(rq) != INVALID_FILE_ATTRIBUTES) {
            wsprintfA(ob, "%s\\src.bin", g_tdir);
            if ((f = fopen(ob, "wb")) != NULL) {
                fwrite((const void*)(uintptr_t)A_SRCCACHE, 1, SW * SH, f);
                fwrite(g_lut, 4, 256, f);
                fclose(f);
            }
            DeleteFileA(rq);
        }
    }
    {
        static int nf;
        if ((nf++ % 700) == 0) dbg("frame %d: ok %d changed %d,%d pitch %u size %u op %u in %u out %u cpitch %u asp0 %u act %d vis %d sh %d ms avg %d max %d img %d\n", nf, ok,
                                    changed ? changed[0] : -1, changed ? changed[1] : -1, g_fpitch,
                                    *(const uint32_t*)(uintptr_t)A_SIZE, *(const uint32_t*)(uintptr_t)A_OP,
                                    *(const uint32_t*)(uintptr_t)A_INMODE, *(const uint32_t*)(uintptr_t)A_OUTMODE,
                                    *(const uint32_t*)(uintptr_t)A_CACHEPITCH, 0, g_nact, g_nvis, g_nsh, (int)(tsum * 100 / 700), (int)(tmax * 100), (int)(g_timg * 100 / 700));
        if (nf % 700 == 1) { tsum = 0; tmax = 0; g_timg = 0; }
    }
#endif
    g_fbuf = NULL;
    *(volatile uint8_t*)(uintptr_t)A_CLRCACHE = 1;
    real_gend(changed);
    if (g_pk_want) pk_modal();
}
/* DOSBox の中の GFX_StartUpdate / GFX_EndUpdate を呼ぶところ（call rel32）を、ここの関数へ向け直す */
static int redirect_calls(uint32_t target, const void *fn)
{
    uint8_t *base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    IMAGE_SECTION_HEADER *sh = IMAGE_FIRST_SECTION(nh);
    int i, n = 0;
    for (i = 0; i < nh->FileHeader.NumberOfSections; i++, sh++) {
        uint8_t *p = base + sh->VirtualAddress;
        uint32_t len = sh->Misc.VirtualSize, k;
        if (!(sh->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        for (k = 0; k + 5 <= len; k++) {
            uint32_t at;
            if (p[k] != 0xe8) continue;
            at = (uint32_t)(uintptr_t)(p + k);
            if (at + 5 + (uint32_t)*(int32_t*)(p + k + 1) == target) {
                DWORD old;
                VirtualProtect(p + k + 1, 4, PAGE_EXECUTE_READWRITE, &old);
                *(int32_t*)(p + k + 1) = (int32_t)((uint32_t)(uintptr_t)fn - (at + 5));
                VirtualProtect(p + k + 1, 4, old, &old);
                n++;
                k += 4;
            }
        }
    }
    return n;
}
static void hires_init(void)
{
    int a, b;
#ifdef QF_TEST
    if (g_nohi) return;
#endif
    real_gstart = (gstart_t)(uintptr_t)A_GSTART;
    real_gend = (gend_t)(uintptr_t)A_GEND;
    a = redirect_calls(A_GSTART, (const void*)my_gstart);
    b = redirect_calls(A_GEND, (const void*)my_gend);
    dbg("hires: %d start / %d end calls redirected\n", a, b);
    g_hires = a > 0 && b > 0;
}
