/* Quest for Glory V 日本語化 DLL（wsock32.dll の代理）
 *  - 文の表（QGM）を読む関数をフックし、英文を訳（EUC-JP）に入れ替えた表を渡す
 *  - フォントの幅・折り返し・描画の関数を差し替え、EUC-JP の 2 バイト文字を GDI で描く
 *  訳文は QG5_JP\text.tsv（UTF-8、英文 \t 訳）。DLL を消せば英語に戻る。
 *  関数の位置はすべてバイト列の検索で求める（sigs.h、tools/mksig.py）。
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#define QJP_SIGS_TABLE
#include "sigs.h"

void proxy_init(void);

static char g_dir[MAX_PATH];   /* ...\QG5_JP\ */
#ifdef QJP_TEST
static FILE *g_log;
void qlog(const char *fmt, ...)
{
    va_list ap;
    if (!g_log) {
        char p[MAX_PATH]; sprintf(p, "%sqjp.log", g_dir);
        g_log = fopen(p, "w");
        if (!g_log) return;
    }
    va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}
#else
#define qlog(...) ((void)0)
#endif

/* ---- メモリ書き換え ---- */
static void wr(uint32_t a, const void *p, int n)
{
    DWORD old;
    VirtualProtect((void *)a, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void *)a, p, n);
    VirtualProtect((void *)a, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)a, n);
}
/* a の先頭 n バイト（命令の切れ目）を退避して fn へ飛ばす。戻り値は元の関数を呼ぶための入口 */
static void *hook(uint32_t a, int n, void *fn)
{
    uint8_t *t, j[5];
    if (!a) return 0;
    t = (uint8_t *)VirtualAlloc(0, 32, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    memcpy(t, (void *)a, n);
    t[n] = 0xE9; *(int32_t *)(t + n + 1) = (int32_t)(a + n - ((uint32_t)t + n + 5));
    j[0] = 0xE9; *(int32_t *)(j + 1) = (int32_t)((uint32_t)fn - (a + 5));
    wr(a, j, 5);
    return t;
}

static uint8_t *read_all(const char *path, int *n)
{
    FILE *f = fopen(path, "rb"); long sz; uint8_t *b;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc(sz + 1); fread(b, 1, sz, f); b[sz] = 0; fclose(f);
    if (n) *n = sz;
    return b;
}

/* ---- 文字コード ---- */
/* UTF-8 → EUC-JP（CP932 を経由。2 バイト文字だけ EUC にし、1 バイトは cp1252 のまま） */
static char *utf8_to_euc(const char *s, int n)
{
    int wn = MultiByteToWideChar(CP_UTF8, 0, s, n, 0, 0);
    WCHAR *w = (WCHAR *)malloc((wn + 1) * 2);
    int i, o = 0; char *out = (char *)malloc(wn * 2 + 1);
    MultiByteToWideChar(CP_UTF8, 0, s, n, w, wn);
    for (i = 0; i < wn; i++) {
        WCHAR c = w[i]; char sj[4]; int sn; BOOL bad = 0;
        if (c < 0x80) { out[o++] = (char)c; continue; }
        if (c == 0x301C) c = 0xFF5E;   /* 波ダッシュ */
        sn = WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, &c, 1, sj, 4, 0, &bad);
        if (sn == 2 && !bad) {
            uint8_t c1 = (uint8_t)sj[0], c2 = (uint8_t)sj[1];
            int a = c1 >= 0xE0 ? c1 - 0xC1 : c1 - 0x81, j1 = a * 2 + 0x21, j2;
            if (c2 >= 0x9F) { j1++; j2 = c2 - 0x7E; }
            else j2 = c2 - 0x1F - (c2 >= 0x80 ? 1 : 0);
            out[o++] = (char)(j1 | 0x80); out[o++] = (char)(j2 | 0x80);
        } else {
            char b; BOOL bd = 0;
            if (WideCharToMultiByte(1252, WC_NO_BEST_FIT_CHARS, &c, 1, &b, 1, 0, &bd) == 1 && !bd) out[o++] = b;
            else out[o++] = '?';
        }
    }
    out[o] = 0; free(w);
    return out;
}
static WCHAR euc_to_wc(uint8_t e1, uint8_t e2)
{
    int j1 = e1 & 0x7F, j2 = e2 & 0x7F, a = (j1 - 0x21) >> 1;
    uint8_t s[2]; WCHAR w = 0;
    s[0] = (uint8_t)(a < 0x1F ? a + 0x81 : a + 0xC1);
    if (j1 & 1) s[1] = (uint8_t)(j2 + 0x1F + (j2 >= 0x60 ? 1 : 0));
    else s[1] = (uint8_t)(j2 + 0x7E);
    MultiByteToWideChar(932, 0, (char *)s, 2, &w, 1);
    return w;
}
static char *utf8_to_1252(const char *s, int n)
{
    int wn = MultiByteToWideChar(CP_UTF8, 0, s, n, 0, 0), bn;
    WCHAR *w = (WCHAR *)malloc((wn + 1) * 2); char *b;
    MultiByteToWideChar(CP_UTF8, 0, s, n, w, wn);
    bn = WideCharToMultiByte(1252, 0, w, wn, 0, 0, 0, 0);
    b = (char *)malloc(bn + 1);
    WideCharToMultiByte(1252, 0, w, wn, b, bn, 0, 0);
    b[bn] = 0; free(w);
    return b;
}
#define ISJ(p) ((uint8_t)(p)[0] >= 0xA1 && (uint8_t)(p)[1] >= 0xA1)

/* ---- 英文 → 訳の表 ---- */
typedef struct ME { struct ME *next; uint32_t h; int kn; const char *v; char k[1]; } ME;
static ME **g_tb; static int g_tn;
static uint32_t fnv(const uint8_t *p, int n)
{
    uint32_t h = 2166136261u; int i;
    for (i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}
static void tput(const char *k, int kn, const char *v)
{
    uint32_t h = fnv((const uint8_t *)k, kn);
    ME *e = (ME *)malloc(sizeof(ME) + kn);
    e->h = h; e->kn = kn; e->v = v; memcpy(e->k, k, kn);
    e->next = g_tb[h & 0xFFFF]; g_tb[h & 0xFFFF] = e; g_tn++;
}
static const char *tget(const char *k, int kn)
{
    uint32_t h = fnv((const uint8_t *)k, kn); ME *e;
    for (e = g_tb[h & 0xFFFF]; e; e = e->next)
        if (e->h == h && e->kn == kn && !memcmp(e->k, k, kn)) return e->v;
    return 0;
}
/* "\n" "\r" "\t" "\\" の書き方を本物に戻す */
static void unesc(char *s)
{
    char *w = s;
    while (*s) {
        if (s[0] == '\\' && s[1]) {
            char c = s[1];
            *w++ = c == 'n' ? '\n' : c == 'r' ? '\r' : c == 't' ? '\t' : c; s += 2;
        } else *w++ = *s++;
    }
    *w = 0;
}
/* text.tsv: 英文 \t 訳 [\t 注記]。# で始まる行は飛ばす。訳が空なら英文のまま */
static void load_text(void)
{
    char path[MAX_PATH]; int n; char *b, *p;
    g_tb = (ME **)calloc(0x10000, sizeof(ME *));
    sprintf(path, "%stext.tsv", g_dir);
    b = (char *)read_all(path, &n);
    if (!b) { qlog("missing text.tsv"); return; }
    p = b;
    if ((uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB) p += 3;
    while (p < b + n && *p) {
        char *e = strchr(p, '\n'), *t, *t2;
        if (!e) e = p + strlen(p);
        *e = 0;
        if (e > p && e[-1] == '\r') e[-1] = 0;
        t = strchr(p, '\t');
        if (t && p[0] != '#') {
            *t = 0;
            t2 = strchr(t + 1, '\t'); if (t2) *t2 = 0;
            if (t[1]) {
                char *k, *v;
                unesc(p); unesc(t + 1);
                k = utf8_to_1252(p, (int)strlen(p));
                v = utf8_to_euc(t + 1, (int)strlen(t + 1));
                tput(k, (int)strlen(k), v); free(k);
            }
        }
        p = e + 1;
    }
    free(b);
    qlog("text.tsv: %d", g_tn);
}

/* ---- QGM（文の表）の差し替え ---- */
static uint32_t g_addr[S_COUNT];
static void *o_parse;
static void qgm_dec(uint8_t *b, int len)
{
    int i, n = len / 4;
    for (i = 0; i < n; i++) {
        uint32_t v = ((uint32_t *)b)[i] ^ 0x0f1acc1d;
        ((uint32_t *)b)[i] = (v >> 15) | (v << 17);
    }
    for (i = n * 4; i < len; i++) b[i] = (uint8_t)~b[i];
}
/* 英文を訳に入れ替えた QGM を作る。何も変えなければ 0 */
static uint8_t *qgm_rebuild(const uint8_t *src, int size, int *outn, int room)
{
    uint32_t ver, cnt, k; const uint8_t *p = src + 16, *end = src + size;
    uint8_t *o, *w; int changed = 0, cap = size * 3 + 4096;
    char tmp[8192];
    if (size < 16 || *(uint32_t *)src != 0x51474d20) return 0;
    ver = *(uint32_t *)(src + 4); cnt = *(uint32_t *)(src + 8);
    if (ver < 3) return 0;
    o = (uint8_t *)malloc(cap); memcpy(o, src, 16); w = o + 16;
    for (k = 0; k < cnt; k++) {
        uint8_t h[32]; int na, tl, fl, hn, i; const char *tr = 0;
        if (p + 32 > end) goto bad;
        memcpy(h, p, 32); p += 32;
        hn = 0;
        if (*(uint32_t *)(h + 0x1c)) hn += 13;
        na = *(int16_t *)(h + 0x10); if (na > 0) hn += na * 13;
        if (p + hn > end) goto bad;
        tl = *(int32_t *)(h + 0x18); fl = *(uint16_t *)(h + 0x12);
        if (ver == 3) fl &= 1;
        {
            const uint8_t *ap = p; p += hn;
            if (tl < 0) tl = 0;
            if (p + tl + 4 > end || tl >= (int)sizeof tmp) goto bad;
            memcpy(tmp, p, tl); tmp[tl] = 0;
            if (fl & 4) qgm_dec((uint8_t *)tmp, tl);
            if (tl) tr = tget(tmp, tl);
            if (tr) { int nl = (int)strlen(tr); changed++;
                *(int32_t *)(h + 0x18) = nl; *(uint16_t *)(h + 0x12) = (uint16_t)(fl & ~4);
                if (ver == 3) *(uint16_t *)(h + 0x12) &= 1;
                memcpy(w, h, 32); w += 32; memcpy(w, ap, hn); w += hn; memcpy(w, tr, nl); w += nl;
            } else {
                memcpy(w, h, 32); w += 32; memcpy(w, ap, hn); w += hn; memcpy(w, p, tl); w += tl;
            }
            p += tl;
            for (i = 0; i < 4; i++) *w++ = *p++;
        }
        if (w - o > cap - 9000) { int off = (int)(w - o); cap *= 2; o = (uint8_t *)realloc(o, cap); w = o + off; }
    }
    if (p != end) qlog("qgm %d: %d bytes left", room, (int)(end - p));
    while (p < end) *w++ = *p++;
    qlog("qgm %d: %u recs, %d translated", room, cnt, changed);
    if (!changed) { free(o); return 0; }
    *outn = (int)(w - o);
    return o;
bad:
    qlog("qgm %d: broken at rec %u", room, k);
    free(o); return 0;
}
typedef int (__fastcall *Parse_t)(void *self, void *edx, uint8_t *buf, int size);
static int __fastcall my_parse(void *self, void *edx, uint8_t *buf, int size)
{
    int n = 0, r, room = *(int *)((char *)self + 4);
    uint8_t *nb = qgm_rebuild(buf, size, &n, room);
    if (!nb) return ((Parse_t)o_parse)(self, 0, buf, size);
    r = ((Parse_t)o_parse)(self, 0, nb, n);
    free(nb);
    return r;
}

/* ---- 日本語の字形（GDI で描いて 0..255 のアルファで持つ） ---- */
static HDC g_dc;
static WCHAR g_face[64] = L"BIZ UDGothic";
static int g_weight = FW_BOLD;
typedef struct { int em; HFONT f; } HF;
static HF g_hf[8]; static int g_nhf;
typedef struct GL { struct GL *next; uint16_t c; uint8_t em; uint8_t a[1]; } GL;
static GL *g_gl[4096];
static void gdi_init(void)
{
    char p[MAX_PATH]; char *b; int n;
    sprintf(p, "%sfont.ttf", g_dir);
    if (AddFontResourceExA(p, FR_PRIVATE, 0) <= 0) qlog("font.ttf not loaded");
    sprintf(p, "%sfont.txt", g_dir);
    b = (char *)read_all(p, &n);
    if (b) {   /* 1 行目に書体名、2 行目に太さ */
        char *l2 = strpbrk(b, "\r\n");
        if (l2) { *l2++ = 0; while (*l2 == '\r' || *l2 == '\n') l2++; if (atoi(l2) > 0) g_weight = atoi(l2); }
        MultiByteToWideChar(CP_UTF8, 0, b, -1, g_face, 63);
        free(b);
    }
    g_dc = CreateCompatibleDC(0);
}
static HFONT gdi_font(int em)
{
    int i;
    for (i = 0; i < g_nhf; i++) if (g_hf[i].em == em) return g_hf[i].f;
    if (g_nhf >= 8) return g_hf[0].f;
    g_hf[g_nhf].em = em;
    g_hf[g_nhf].f = CreateFontW(-em, 0, 0, 0, g_weight, 0, 0, 0, SHIFTJIS_CHARSET, OUT_TT_ONLY_PRECIS,
                                CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, g_face);
    return g_hf[g_nhf++].f;
}
/* 4 倍で描いて縮める（細い線が割れないよう、1/4 画素ずらし 16 通りから一番くっきりする位置を選ぶ） */
#define SS 4
static void render(WCHAR wc, int em, uint8_t *dst)
{
    static uint8_t buf[256 * 256];
    static uint16_t hi[(32 * SS + 16) * (32 * SS + 16)];
    GLYPHMETRICS gm; MAT2 m = { {0, 1}, {0, 0}, {0, 0}, {0, 1} };
    int n, x, y, bw, ox, oy, W = em * SS + 16, sx, sy, bsx = 0, bsy = 0; double best = -1;
    memset(dst, 0, em * em);
    if (wc == 0x3000 || em > 32) return;
    SelectObject(g_dc, gdi_font(em * SS));
    n = GetGlyphOutlineW(g_dc, wc, GGO_GRAY8_BITMAP, &gm, sizeof buf, buf, &m);
    if (n == GDI_ERROR || n == 0) return;
    bw = (gm.gmBlackBoxX + 3) & ~3;
    memset(hi, 0, W * W * sizeof hi[0]);
    ox = (em * SS - (int)gm.gmCellIncX) / 2 + gm.gmptGlyphOrigin.x + 8;
    oy = em * SS * 88 / 100 - gm.gmptGlyphOrigin.y + 8;
    for (y = 0; y < (int)gm.gmBlackBoxY; y++) {
        int dy = oy + y;
        if (dy < 0 || dy >= W) continue;
        for (x = 0; x < (int)gm.gmBlackBoxX; x++) { int dx = ox + x; if (dx >= 0 && dx < W) hi[dy * W + dx] = buf[y * bw + x]; }
    }
    for (sy = -2; sy <= 1; sy++) for (sx = -2; sx <= 1; sx++) {
        double e = 0;
        for (y = 0; y < em; y++) for (x = 0; x < em; x++) {
            int i, j, t = 0, by = y * SS + 8 + sy, bx = x * SS + 8 + sx;
            for (j = 0; j < SS; j++) for (i = 0; i < SS; i++) t += hi[(by + j) * W + bx + i];
            e += (double)t * t;
        }
        if (e > best) { best = e; bsx = sx; bsy = sy; }
    }
    for (y = 0; y < em; y++) for (x = 0; x < em; x++) {
        int i, j, t = 0, v, by = y * SS + 8 + bsy, bx = x * SS + 8 + bsx;
        for (j = 0; j < SS; j++) for (i = 0; i < SS; i++) t += hi[(by + j) * W + bx + i];
        v = t * 255 / (64 * SS * SS);
        dst[y * em + x] = (uint8_t)(v > 255 ? 255 : v);
    }
}
static const uint8_t *glyph(uint16_t c, int em)
{
    int h = (c * 31 + em) & 4095; GL *g;
    for (g = g_gl[h]; g; g = g->next) if (g->c == c && g->em == em) return g->a;
    if (!g_dc) gdi_init();
    g = (GL *)malloc(sizeof(GL) + em * em);
    g->c = c; g->em = (uint8_t)em;
    render(euc_to_wc((uint8_t)(c >> 8), (uint8_t)c), em, g->a);
    g->next = g_gl[h]; g_gl[h] = g;
    return g->a;
}

/* ---- フォント（this+4 がフォントのデータ：+0 高さ +4 ベースライン +8 字間 +0x18 幅表） ---- */
typedef struct { int h, asc, sp, desc, f10, f14; signed char w[0x200]; } FD;
#define FDATA(self) (*(FD **)((char *)(self) + 4))
static int jp_em(FD *f)
{
    if (f->h >= 22) return 20;
    if (f->h >= 17) return 16;
    return 12;
}
static int jp_adv(FD *f) { return jp_em(f); }
/* n バイトの幅（n<0 なら NUL まで） */
static int str_w(FD *f, const uint8_t *s, int n)
{
    int w = 0, i = 0, cnt = 0;
    while ((n < 0 || i < n) && s[i]) {
        if (ISJ(s + i) && (n < 0 || i + 1 < n)) { w += jp_adv(f) + f->sp; i += 2; }
        else { w += f->w[s[i]] + f->sp; i++; }
        cnt++;
    }
    w -= f->sp;
    return w < 0 ? 0 : w;
}
static int has_jp(const uint8_t *s, int n)
{
    int i;
    for (i = 0; (n < 0 || i < n) && s[i]; i++) if (s[i] >= 0xA1 && s[i + 1] >= 0xA1) return 1;
    return 0;
}
static int __fastcall my_width(void *self, void *edx, const uint8_t *s) { return str_w(FDATA(self), s, -1); }
static int __fastcall my_widthn(void *self, void *edx, const uint8_t *s, int n) { return str_w(FDATA(self), s, n); }
static int __fastcall my_fit(void *self, void *edx, const uint8_t *s, int maxw)
{
    FD *f = FDATA(self); int w = -f->sp, i = 0;
    while (s[i]) {
        int cw, step = 1;
        if (ISJ(s + i)) { cw = jp_adv(f); step = 2; } else cw = f->w[s[i]];
        w += cw + f->sp;
        if (w > maxw) break;
        i += step;
    }
    return i;
}

/* 描画先 {ptr, pitch} に 1 字を描く。color は 0..1 の RGB */
typedef struct { uint16_t *p; int pitch; } Surf;
static uint32_t g_disp_pp;   /* ゲームの画面情報のポインタの置き場所（+0x44 が 0 以外なら 555） */
static void put_glyph(FD *f, Surf *sf, int x, int y, uint16_t c, const double *col)
{
    int em = jp_em(f), xx, yy, is555 = 1, top;
    const uint8_t *a = glyph(c, em);
    int cr = (int)(col[0] * 31 + 0.5), cg, cb = (int)(col[2] * 31 + 0.5);
    if (g_disp_pp && *(void **)g_disp_pp) is555 = *(int *)((char *)*(void **)g_disp_pp + 0x44) != 0;
    cg = is555 ? (int)(col[1] * 31 + 0.5) : (int)(col[1] * 63 + 0.5);
    /* 字の上端: ベースライン y から em の 88% 上（英字の大文字と中心をそろえるため 1 下げる） */
    top = y - em * 88 / 100 + 1;
    /* 浮き彫りのあるフォント（+0x10）は、右下 1 画素の背景を明るくする */
    if (f->f10) for (yy = 0; yy < em; yy++) {
        int sy = top + yy + 1; uint16_t *row;
        if (sy < 0 || sy >= 480) continue;
        row = (uint16_t *)((char *)sf->p + sy * sf->pitch);
        for (xx = 0; xx < em; xx++) {
            int v = a[yy * em + xx], sx = x + xx + 1, r, g, b, k; uint16_t d;
            if (!v || sx < 0 || sx >= 640) continue;
            if (yy + 1 < em && xx + 1 < em && a[(yy + 1) * em + xx + 1] >= v) continue;   /* 字の中は明るくしない */
            d = row[sx]; k = 256 + v * 160 / 255;
            if (is555) { r = d >> 10 & 31; g = d >> 5 & 31; b = d & 31; }
            else { r = d >> 11 & 31; g = d >> 5 & 63; b = d & 31; }
            r = r * k >> 8; g = g * k >> 8; b = b * k >> 8;
            if (r > 31) r = 31; if (b > 31) b = 31; if (g > (is555 ? 31 : 63)) g = is555 ? 31 : 63;
            row[sx] = is555 ? (uint16_t)(r << 10 | g << 5 | b) : (uint16_t)(r << 11 | g << 5 | b);
        }
    }
    for (yy = 0; yy < em; yy++) {
        uint16_t *row;
        int sy = top + yy;
        if (sy < 0 || sy >= 480) continue;
        row = (uint16_t *)((char *)sf->p + sy * sf->pitch);
        for (xx = 0; xx < em; xx++) {
            int v = a[yy * em + xx], sx = x + xx, r, g, b; uint16_t d;
            if (!v || sx < 0 || sx >= 640) continue;
            d = row[sx];
            if (is555) { r = d >> 10 & 31; g = d >> 5 & 31; b = d & 31; }
            else { r = d >> 11 & 31; g = d >> 5 & 63; b = d & 31; }
            r += (cr - r) * v / 255; g += (cg - g) * v / 255; b += (cb - b) * v / 255;
            row[sx] = is555 ? (uint16_t)(r << 10 | g << 5 | b) : (uint16_t)(r << 11 | g << 5 | b);
        }
    }
}
typedef int (__fastcall *Draw_t)(void *self, void *edx, const uint8_t *s, Surf *sf, int *pos, const double *col, int flag);
typedef int (__fastcall *DrawN_t)(void *self, void *edx, const uint8_t *s, int n, Surf *sf, int *pos, const double *col, int flag);
static void *o_draw, *o_drawn;
#ifdef QJP_TEST
void test_drawn(const uint8_t *s, int n, int x, int y);
#endif
static int jp_draw(void *self, const uint8_t *s, int n, Surf *sf, int *pos, const double *col, int flag)
{
    FD *f = FDATA(self); int x = pos[0], i = 0, r = 0;
    char run[1024];
    while ((n < 0 || i < n) && s[i]) {
        if (ISJ(s + i)) {
            put_glyph(f, sf, x, pos[1], (uint16_t)(s[i] << 8 | s[i + 1]), col);
            x += jp_adv(f) + f->sp; i += 2;
        } else {
            int k = 0, p2[2];
            while ((n < 0 || i < n) && s[i] && !ISJ(s + i) && k < 1023) run[k++] = (char)s[i++];
            run[k] = 0;
            p2[0] = x; p2[1] = pos[1];
            r = ((Draw_t)o_draw)(self, 0, (uint8_t *)run, sf, p2, col, flag);
            x += str_w(f, (uint8_t *)run, k) + f->sp;
        }
    }
    return r;
}
static int __fastcall my_draw(void *self, void *edx, const uint8_t *s, Surf *sf, int *pos, const double *col, int flag)
{
#ifdef QJP_TEST
    test_drawn(s, -1, pos[0], pos[1]);
#endif
    if (!has_jp(s, -1)) return ((Draw_t)o_draw)(self, 0, s, sf, pos, col, flag);
    return jp_draw(self, s, -1, sf, pos, col, flag);
}
static int __fastcall my_drawn(void *self, void *edx, const uint8_t *s, int n, Surf *sf, int *pos, const double *col, int flag)
{
#ifdef QJP_TEST
    test_drawn(s, n, pos[0], pos[1]);
#endif
    if (!has_jp(s, n)) return ((DrawN_t)o_drawn)(self, 0, s, n, sf, pos, col, flag);
    return jp_draw(self, s, n, sf, pos, col, flag);
}

/* ---- 1 行の長さ（TextMan、this+4.. がフォント表、+0x18 が書式→フォント番号） ----
 * 元は半角空白・'-'・改行の後でしか折らない。日本語の字の間でも折る（行頭・行末の禁則つき） */
static uint8_t g_bcls[65536];   /* 1:行頭禁則 2:行末禁則 */
static void breaks_init(void)
{
    static const char *nb = "、。，．！？…‥ー」』）】〕〉》ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ々・：；～";
    static const char *na = "「『（【〔〈《";
    const char *ls[2] = { nb, na }; int f;
    for (f = 0; f < 2; f++) {
        char *e = utf8_to_euc(ls[f], (int)strlen(ls[f])); uint8_t *p;
        for (p = (uint8_t *)e; p[0] && p[1]; p += 2) g_bcls[p[0] << 8 | p[1]] |= (uint8_t)(1 << f);
        free(e);
    }
}
static int __fastcall my_wrap(void *self, void *edx, const uint8_t *s, int maxw, int style)
{
    int fi = *(int *)((char *)self + 0x18 + style * 4);
    void *font = *(void **)((char *)self + 4 + fi * 4);
    int len = (int)strlen((const char *)s), n = my_fit(font, 0, s, maxw), i, nl;
    const uint8_t *q = (const uint8_t *)memchr(s, '\n', len);
    nl = q ? (int)(q - s) + 1 : -1;
    if (n < len) {
        if (s[n] == ' ') n++;
        else {
            /* n の手前で折れる位置を探す */
            int best = 0;
            for (i = 0; i < n; ) {
                int step = ISJ(s + i) ? 2 : 1, j = i + step;
                if (j <= n && j > 0) {
                    int pj = ISJ(s + i), nj = j < len && ISJ(s + j);
                    uint16_t pc = pj ? (uint16_t)(s[i] << 8 | s[i + 1]) : 0, nc = nj ? (uint16_t)(s[j] << 8 | s[j + 1]) : 0;
                    if (s[i] == ' ' || s[i] == '-' || s[i] == '\n') best = j;
                    else if ((pj || nj) && !(nj && (g_bcls[nc] & 1)) && !(pj && (g_bcls[pc] & 2))
                             && !(!pj && !nj)) best = j;
                    if (!pj && nj && (g_bcls[nc] & 1)) { /* 英字の直後に句読点: 切らない */ }
                }
                i += step;
            }
            /* 元の処理と同じく、行頭に空白を残さない */
            if (best > 0) n = best;
            while (n < len && s[n] == ' ') n++;
        }
    }
    if (nl >= 0 && nl < n) n = nl;
    if (n <= 0) n = len ? (ISJ(s) ? 2 : 1) : 0;
    return n;
}

/* 行の高さ: 元は「高さ+下の余白（負）」。日本語の字が重ならないよう em+2 以上にする */
static int __fastcall my_height(void *self, void *edx, int style)
{
    int fi = *(int *)((char *)self + 0x18 + style * 4);
    FD *f = FDATA(*(void **)((char *)self + 4 + fi * 4));
    int h = f->h + f->desc, m = jp_em(f) + 2;
    return h < m ? m : h;
}

/* ---- ムービーの字幕（01.MOV オープニングだけ台詞がある） ----
 * Movie::Play の番号が 1 以下なら 01.MOV。Movie::Update（毎フレーム）の後に、映像の下の黒い帯へ GDI で描く。
 * 字幕は QG5_JP\movie01.tsv（開始ms \t 終了ms \t 訳文 [\t 英文]） */
typedef struct { int t0, t1; WCHAR *w; } Sub;
static Sub g_sub[64]; static int g_nsub;
static int g_mv_on; static DWORD g_mv_t0; static int g_mv_cur = -2; static DWORD g_mv_last;
static void *o_mvplay, *o_mvupd;
static void load_movie(void)
{
    char path[MAX_PATH]; int n; char *b, *p;
    sprintf(path, "%smovie01.tsv", g_dir);
    b = (char *)read_all(path, &n);
    if (!b) return;
    p = b;
    if ((uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB) p += 3;
    while (p < b + n && *p && g_nsub < 64) {
        char *e = strchr(p, '\n'), *t1, *t2, *t3;
        if (!e) e = p + strlen(p);
        *e = 0; if (e > p && e[-1] == '\r') e[-1] = 0;
        if (p[0] != '#' && (t1 = strchr(p, '\t')) && (t2 = strchr(t1 + 1, '\t'))) {
            int wn;
            t3 = strchr(t2 + 1, '\t'); if (t3) *t3 = 0;
            g_sub[g_nsub].t0 = atoi(p); g_sub[g_nsub].t1 = atoi(t1 + 1);
            unesc(t2 + 1);
            wn = MultiByteToWideChar(CP_UTF8, 0, t2 + 1, -1, 0, 0);
            g_sub[g_nsub].w = (WCHAR *)malloc(wn * 2);
            MultiByteToWideChar(CP_UTF8, 0, t2 + 1, -1, g_sub[g_nsub].w, wn);
            g_nsub++;
        }
        p = e + 1;
    }
    free(b);
    qlog("movie01.tsv: %d", g_nsub);
}
static HWND game_hwnd(void)
{
    if (!g_disp_pp || !*(void **)g_disp_pp) return 0;
    return *(HWND *)((char *)*(void **)g_disp_pp + 0x1c);
}
/* 帯 (0,412)-(640,480) を黒で塗り、字幕を白・黒縁で描く */
static void sub_paint(int k)
{
    HWND w = game_hwnd(); HDC dc, m; HBITMAP bm; RECT rc, cr; int ox, oy, W = 640, H = 66;
    static HFONT f;
    if (!w) return;
    if (!g_dc) gdi_init();
    if (!f) f = CreateFontW(-20, 0, 0, 0, FW_BOLD, 0, 0, 0, SHIFTJIS_CHARSET, OUT_TT_ONLY_PRECIS,
                            CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, g_face);
    GetClientRect(w, &cr);
    ox = (cr.right - 640) / 2; if (ox < 0) ox = 0;
    oy = (cr.bottom - 480) / 2 + 413; if (oy < 0) oy = 0;
    dc = GetDC(w);
    m = CreateCompatibleDC(dc); bm = CreateCompatibleBitmap(dc, W, H);
    SelectObject(m, bm);
    rc.left = 0; rc.top = 0; rc.right = W; rc.bottom = H;
    FillRect(m, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
    if (k >= 0) {
        RECT t = { 20, 0, W - 20, H }, q; int dx, dy, th;
        SelectObject(m, f); SetBkMode(m, TRANSPARENT);
        q = t; DrawTextW(m, g_sub[k].w, -1, &q, DT_CENTER | DT_WORDBREAK | DT_CALCRECT);
        th = q.bottom - q.top; t.top = (H - th) / 2; t.bottom = t.top + th + 2;
        SetTextColor(m, RGB(0, 0, 0));
        for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) if (dx || dy) {
            RECT u = t; OffsetRect(&u, dx, dy); DrawTextW(m, g_sub[k].w, -1, &u, DT_CENTER | DT_WORDBREAK);
        }
        SetTextColor(m, RGB(255, 255, 255));
        DrawTextW(m, g_sub[k].w, -1, &t, DT_CENTER | DT_WORDBREAK);
    }
    BitBlt(dc, ox, oy, W, H, m, 0, 0, SRCCOPY);
    DeleteObject(bm); DeleteDC(m); ReleaseDC(w, dc);
}
typedef char (__fastcall *MvPlay_t)(void *self, void *edx, int num, void *cb, int flag);
static char __fastcall my_mvplay(void *self, void *edx, int num, void *cb, int flag)
{
    char r = ((MvPlay_t)o_mvplay)(self, 0, num, cb, flag);
    qlog("movie play %d -> %d", num, r);
    g_mv_on = r && num <= 1 && g_nsub;
    g_mv_t0 = GetTickCount(); g_mv_cur = -2;
    return r;
}
typedef void (__fastcall *MvUpd_t)(void *self, void *edx);
static void __fastcall my_mvupd(void *self, void *edx)
{
    ((MvUpd_t)o_mvupd)(self, 0);
    if (!g_mv_on) return;
    if (!*(int *)self) { g_mv_on = 0; return; }
    {
        int t = (int)(GetTickCount() - g_mv_t0), k = -1, i;
        for (i = 0; i < g_nsub; i++) if (t >= g_sub[i].t0 && t < g_sub[i].t1) { k = i; break; }
        if (k != g_mv_cur || GetTickCount() - g_mv_last > 400) {
            sub_paint(k); g_mv_cur = k; g_mv_last = GetTickCount();
        }
    }
}

/* ---- 位置の検索 ---- */
static uint32_t g_text_lo, g_text_hi;
static uint32_t sig_find(const Sig *g)
{
    uint8_t b[160], m[160]; int n = 0, hits = 0, k = -1, i; const char *p = g->pat; uint32_t a, hit = 0, r;
    while (*p && n < 160) {
        if (*p == ' ') { p++; continue; }
        if (p[0] == '?') { b[n] = 0; m[n++] = 0; p += 2; continue; }
        { char h[3]; h[0] = p[0]; h[1] = p[1]; h[2] = 0; b[n] = (uint8_t)strtoul(h, 0, 16); m[n++] = 1; p += 2; }
    }
    for (i = 0; i < n; i++) if (m[i]) { k = i; break; }
    if (k < 0) return 0;
    for (a = g_text_lo; a + n <= g_text_hi; a++) {
        const uint8_t *c = (const uint8_t *)a;
        if (c[k] != b[k]) continue;
        for (i = 0; i < n; i++) if (m[i] && c[i] != b[i]) break;
        if (i < n) continue;
        if (++hits > 1) break;
        hit = a;
    }
    if (hits != 1) { qlog("sig %s: %d hits", g->name, hits); return 0; }
    r = hit + g->off;
    if (g->kind == 1) return *(uint32_t *)r;
    if (g->kind == 2) {
        if (*(uint8_t *)r != 0xe8) return 0;
        r = r + 5 + *(int32_t *)(r + 1);
        return (r >= g_text_lo && r < g_text_hi) ? r : 0;
    }
    return r;
}
static int resolve(void)
{
    HMODULE exe = GetModuleHandleA(0);
    IMAGE_DOS_HEADER *d = (IMAGE_DOS_HEADER *)exe; IMAGE_NT_HEADERS *h; IMAGE_SECTION_HEADER *sec; int i;
    if (d->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    h = (IMAGE_NT_HEADERS *)((char *)exe + d->e_lfanew);
    sec = IMAGE_FIRST_SECTION(h);
    for (i = 0; i < h->FileHeader.NumberOfSections; i++)
        if (!strncmp((char *)sec[i].Name, ".text", 8)) { g_text_lo = (uint32_t)exe + sec[i].VirtualAddress; g_text_hi = g_text_lo + sec[i].Misc.VirtualSize; }
    if (!g_text_lo) return 0;
    for (i = 0; i < S_COUNT; i++) {
        g_addr[i] = sig_find(&g_sigs[i]);
        qlog("sig %-10s %08x", g_sigs[i].name, g_addr[i]);
        if (!g_addr[i]) return 0;
    }
    /* Draw の中の mov edx,[画面情報] から置き場所を読む */
    {
        const uint8_t *q = (const uint8_t *)g_addr[S_F_DRAW] + 0xb2;
        if (q[0] == 0x8b && q[1] == 0x15) g_disp_pp = *(uint32_t *)(q + 2);
        qlog("disp %08x", g_disp_pp);
    }
    return 1;
}

#ifdef QJP_TEST
void test_install(void);
#endif
static void init(void)
{
    char exe[MAX_PATH], *s;
    GetModuleFileNameA(0, exe, MAX_PATH);
    s = strrchr(exe, '\\'); if (s) s[1] = 0;
    sprintf(g_dir, "%sQG5_JP\\", exe);
    if (!resolve()) { qlog("not QfG5.exe"); return; }
    load_text();
    breaks_init();
    o_parse = hook(g_addr[S_QGM_PARSE], 6, my_parse);
    hook(g_addr[S_F_WIDTH], 8, my_width);
    hook(g_addr[S_F_WIDTHN], 6, my_widthn);
    hook(g_addr[S_F_FIT], 7, my_fit);
    o_draw = hook(g_addr[S_F_DRAW], 5, my_draw);
    o_drawn = hook(g_addr[S_F_DRAWN], 5, my_drawn);
    hook(g_addr[S_TM_WRAP], 8, my_wrap);
    hook(g_addr[S_TM_HEIGHT], 8, my_height);
    load_movie();
    if (g_nsub) {
        o_mvplay = hook(g_addr[S_MV_PLAY], 7, my_mvplay);
        o_mvupd = hook(g_addr[S_MV_UPDATE], 6, my_mvupd);
    }
#ifdef QJP_TEST
    test_install();
#endif
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        proxy_init();
        init();
    }
    return TRUE;
}
const char *qjp_dir(void) { return g_dir; }
