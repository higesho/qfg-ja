/*
 * Quest for Glory 日本語化パッチ（実行時部分）
 * DOSBox に winmm.dll の代理として読み込まれる。ゲームのファイルは書き換えない。
 * DOSBox の中の番地は型（sigs.h）で探す。インタプリタの差し込み先も、ファイルの中身を型で探して決める。
 *
 * DOSBox がファイルを開くとき（fopen）に、次のファイルは手を入れた写し（%LOCALAPPDATA%\QFG_JP\<作品>）を渡す:
 *  - RESOURCE.MAP / RESOURCE.000: 日本語のメッセージ（パッチデータの 'M' 節）と、作り直した字体を末尾に足し、表をそこへ向ける
 *  - <番号>.MSG（パッチファイル）: 同じく日本語のメッセージ
 *  - インタプリタ（SCIDHUV.EXE）: 1 文字を描く所（StdChar）と、行の折り返し（GetLongest）に DOSBox のコールバック（FE 38 nn 00）を置く
 * 字体: 0x20-0x7E は送り 4 の美咲半角、0x80-0xBF（日本語の 1 バイト目）は幅 0、0xC0-0xFF（2 バイト目）は幅 8 の空欄。
 *       2 バイト目を描く直前に、その欄へ美咲 8x8 の字形を書く。DOSBox が 2 倍以上に拡大した画面には東雲 16 で描き直す（hires.inc）。
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdarg.h>
#include "resource.h"

void proxy_init(void);
#ifdef QF_TEST
void testio_init(void);
#endif

static char g_dir[MAX_PATH];
static char g_tdir[MAX_PATH];                /* 試験の入出力（log・drawn・*.req・*.bin）。試験版で QF_GAME があれば g_dir\<QF_GAME> */
#ifndef QF_TEST
#define dbg(...) ((void)0)
#else
static FILE *g_log;
static int g_logon;
static void dbg(const char *fmt, ...)
{
    va_list ap;
    if (!g_logon) return;
    if (!g_log) {
        char p[MAX_PATH];
        wsprintfA(p, "%s\\log.txt", g_tdir);
        g_log = fopen(p, "a");
        if (!g_log) return;
    }
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}
#endif

#include "dbx.inc"
#include "blast.inc"

/* ------------------------------------------------------- パッチデータ
 * 'QFJ1', u32 節の数, 節 {u8 種類, u32 長さ, 中身}
 *  'G' 字形: u32 件数, {u16 符号, u8 禁則（1 行頭に置かない, 2 行末に置かない, 4 半角）, u8 0, u8 美咲[8], u16 東雲16[16]}
 *  'M' メッセージ: 作品名[4], u32 件数, {u16 番号, u32 長さ, リソースの中身（圧縮なし）}
 */
typedef struct { uint8_t m[8]; uint16_t s[16]; uint8_t kin; } glyph_t;
static glyph_t *g_gl;
static int g_ngl;
static uint16_t *g_code2g;          /* 符号 → 字形の番号 + 1 */
static const uint8_t *g_blob;
static uint32_t g_blob_len, g_blob_crc;
#define MAXM 8
static const uint8_t *g_msec[MAXM];
static const uint8_t *g_isec;
static const uint8_t *g_hsec[MAXM];
static int g_nhsec;
static const uint8_t *g_ssec[MAXM], *g_xsec[MAXM];     /* SCI0: スクリプトの文字列 'S'、TEXT 'X' */
static int g_nssec, g_nxsec;
static int g_sci0;                                     /* SCI0 のインタプリタに差し込んだ */
static int g_nmsec;
static int g_enabled;
static CRITICAL_SECTION g_cs;
#define IS_LEAD(c) ((c) >= 0x80 && (c) < 0xc0)
#define IS_TRAIL(c) ((c) >= 0xc0)
#define JPW 8
#define ASCW 4
#define HALF_KIN 4

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xffffffffu, k;
    while (n--) { c ^= *p++; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1))); }
    return ~c;
}
static int load_blob(HMODULE self)
{
    HRSRC r = FindResourceA(self, MAKEINTRESOURCEA(IDR_PATCH), (LPCSTR)RT_RCDATA);
    const uint8_t *p, *end;
    uint32_t ns, i;
    if (!r) return 0;
    g_blob = (const uint8_t*)LockResource(LoadResource(self, r));
    g_blob_len = SizeofResource(self, r);
    if (!g_blob || g_blob_len < 8 || memcmp(g_blob, "QFJ1", 4)) return 0;
    { static const char bid[] = __DATE__ " " __TIME__;      /* 写しはビルドごとに作り直す */
      g_blob_crc = crc32(g_blob, g_blob_len) ^ crc32((const uint8_t*)bid, sizeof bid - 1); }
    ns = *(const uint32_t*)(g_blob + 4);
    p = g_blob + 8; end = g_blob + g_blob_len;
    g_code2g = (uint16_t*)calloc(65536, 2);
    for (i = 0; i < ns && p + 5 <= end; i++) {
        uint8_t t = p[0];
        uint32_t len = *(const uint32_t*)(p + 1), k;
        const uint8_t *d = p + 5;
        if (t == 'G') {
            uint32_t n = *(const uint32_t*)d;
            const uint8_t *q = d + 4;
            g_gl = (glyph_t*)calloc(n + 1, sizeof(glyph_t));
            for (k = 0; k < n; k++, q += 44) {
                uint16_t c = *(const uint16_t*)q;
                memcpy(g_gl[k].m, q + 4, 8);
                memcpy(g_gl[k].s, q + 12, 32);
                g_gl[k].kin = q[2];
                g_code2g[c] = (uint16_t)(k + 1);
            }
            g_ngl = (int)n;
        } else if (t == 'M' && g_nmsec < MAXM) g_msec[g_nmsec++] = d;
        else if (t == 'I') g_isec = d;
        else if (t == 'H' && g_nhsec < MAXM) g_hsec[g_nhsec++] = d;
        else if (t == 'S' && g_nssec < MAXM) g_ssec[g_nssec++] = d;
        else if (t == 'X' && g_nxsec < MAXM) g_xsec[g_nxsec++] = d;
        p = d + len;
    }
    return g_ngl > 0;
}
static int glyph_of(uint8_t a, uint8_t b)
{
    int g = g_code2g[(a << 8) | b];
    return g ? g - 1 : (g_code2g[0x80c0] ? g_code2g[0x80c0] - 1 : -1);    /* 無い字は表の先頭（□） */
}

#include "hires.inc"

/* ------------------------------------------------------------ 作品ごとの情報 */
typedef struct {
    const char *id;           /* "QG1" */
    const char *exe;          /* インタプリタのファイル名（同じフォルダにあれば、その作品） */
    int sci0;                 /* 1: SCI0（表・巻・インタプリタの形が違う） */
    int lz;                   /* 1: インタプリタが LZEXE で縮めてある */
    int m5;                   /* 1: 表の項目が 5 バイト（u16 番号, u24 位置/2）。0: 6 バイト */
    const char *mark;         /* 同じ名前のインタプリタの作品を見分けるファイル（NULL: 見ない） */
    int msgvol;               /* 1: メッセージは MESSAGE.MAP / RESOURCE.MSG にある */
} game_t;
static const game_t GAMES[] = {
    {"QG1", "SCIDHUV.EXE", 0, 0, 0, NULL, 0},
    {"QG2", "SCIV.EXE", 1, 1, 0, NULL, 0},
    {"QG3", "SIERRA.EXE", 0, 1, 1, "MESSAGE.MAP", 1},
    {"QG4", "SIERRA.EXE", 0, 0, 0, "FLYBY.AVI", 0},      /* 32 ビット（sci32.inc） */
};
/* 表の項目の形（今の作品）。項目の位置 q から巻の位置を読む／書く */
static int g_m5;
#define MSTEP ((uint32_t)(g_m5 ? 5 : 6))
static uint32_t ment_get(const uint8_t *m, uint32_t q)
{
    if (g_m5) return ((uint32_t)m[q + 2] | ((uint32_t)m[q + 3] << 8) | ((uint32_t)m[q + 4] << 16)) * 2;
    return *(const uint32_t*)(m + q + 2);
}
static void ment_set(uint8_t *m, uint32_t q, uint32_t off)
{
    if (g_m5) { off >>= 1; m[q + 2] = (uint8_t)off; m[q + 3] = (uint8_t)(off >> 8); m[q + 4] = (uint8_t)(off >> 16); }
    else *(uint32_t*)(m + q + 2) = off;
}
#define NGAMES (sizeof GAMES / sizeof GAMES[0])
static const uint8_t *sec_of(const uint8_t *const *tab, int n, const char *id)
{
    int i;
    for (i = 0; i < n; i++) if (!memcmp(tab[i], id, strlen(id)) && tab[i][strlen(id)] == 0) return tab[i];
    return NULL;
}
static const uint8_t *msec_of(const char *id) { return sec_of(g_msec, g_nmsec, id); }
/* メッセージ n の日本語（'M' 節の項目 {u16 番号, u16 件数, {u8 noun, verb, cond, seq, u16 長さ, 本文}}。無ければ NULL） */
static const uint8_t *msg_of(const uint8_t *ms, uint16_t n)
{
    uint32_t cnt, i;
    const uint8_t *q;
    if (!ms) return NULL;
    cnt = *(const uint32_t*)(ms + 4);
    q = ms + 8;
    for (i = 0; i < cnt; i++) {
        uint16_t num = *(const uint16_t*)q, nr = *(const uint16_t*)(q + 2), k;
        const uint8_t *e = q;
        q += 4;
        for (k = 0; k < nr; k++) q += 6 + *(const uint16_t*)(q + 4);
        if (num == n) return e;
    }
    return NULL;
}
/* 元のメッセージのリソースに日本語を入れたものを作る。形: u32 版, u16 長さ-6, u16 件数, 項目（版 4000 未満は 10 バイト、
 * 以上は 11 バイト。+5 が本文の位置）, 本文（NUL 終わり） */
static uint8_t *make_msg(const uint8_t *src, uint32_t sn, const uint8_t *ent, uint32_t *outn)
{
    uint32_t ver, rs, hs, cnt, i, pos;
    uint16_t nr = *(const uint16_t*)(ent + 2);
    uint8_t *o;
    if (sn < 8) return NULL;
    ver = *(const uint32_t*)src;
    rs = ver >= 4000 ? 11 : 10;
    hs = ver >= 4000 ? 10 : 8;                   /* 版 4000 以上は見出しに u16 が一つ多い（件数は +8） */
    cnt = *(const uint16_t*)(src + hs - 2);
    if (hs + cnt * rs > sn) return NULL;
    o = (uint8_t*)malloc(sn * 4 + 65536);
    memcpy(o, src, hs + cnt * rs);
    pos = hs + cnt * rs;
    for (i = 0; i < cnt; i++) {
        const uint8_t *r = src + hs + i * rs, *q = ent + 4, *jt = NULL;
        uint16_t so = *(const uint16_t*)(r + 5), l = 0xffff, k;
        for (k = 0; k < nr; k++) {          /* noun, verb, cond, seq が同じ項目の訳 */
            if (!memcmp(q, r, 4)) { l = *(const uint16_t*)(q + 4); jt = q + 6; break; }
            q += 6 + *(const uint16_t*)(q + 4);
        }
        *(uint16_t*)(o + hs + i * rs + 5) = (uint16_t)pos;
        if (l == 0xffff) {
            uint32_t e = so;
            while (e < sn && src[e]) e++;
            if (so < sn) { memcpy(o + pos, src + so, e - so); pos += e - so; }
        } else { memcpy(o + pos, jt, l); pos += l; }
        o[pos++] = 0;
        if (pos > 0xff00) { free(o); return NULL; }
    }
    *(uint16_t*)(o + 4) = (uint16_t)(pos - 6);
    *outn = pos;
    return o;
}

/* ------------------------------------------------------------ 字体の幅（折り返しの計算に使う） */
#define MAXF 32
typedef struct { uint16_t num, height; uint8_t w[256]; int used; } fontw_t;
static fontw_t g_fw[MAXF];
static const fontw_t *font_w(uint16_t n)
{
    int i;
    for (i = 0; i < MAXF; i++) if (g_fw[i].used && g_fw[i].num == n) return &g_fw[i];
    return NULL;
}
static void font_w_set(uint16_t n, const uint8_t *f, uint32_t len)
{
    int i, c, cnt;
    fontw_t *e = NULL;
    for (i = 0; i < MAXF; i++) if (g_fw[i].used && g_fw[i].num == n) { e = &g_fw[i]; break; }
    for (i = 0; !e && i < MAXF; i++) if (!g_fw[i].used) e = &g_fw[i];
    if (!e || len < 6) return;
    e->used = 1; e->num = n; e->height = *(const uint16_t*)(f + 4);
    cnt = *(const uint16_t*)(f + 2);
    memset(e->w, 0, 256);
    for (c = 0; c < cnt && c < 256 && (uint32_t)(6 + 2 * c + 2) <= len; c++) {
        uint16_t o = *(const uint16_t*)(f + 6 + 2 * c);
        if (o < len) e->w[c] = f[o];
    }
}

/* 作り直した字体: 0-0x1F と 0x7F は元の字、0x20-0x7E は美咲半角（送り 4）、0x80-0xBF は幅 0、0xC0-0xFF は幅 8 の空欄 */
static uint8_t *build_font(const uint8_t *f, uint32_t len, uint32_t *outn)
{
    uint16_t cnt = *(const uint16_t*)(f + 2), h = *(const uint16_t*)(f + 4);
    uint8_t *o = (uint8_t*)calloc(1, 6 + 512 + 256 * 20 + len);
    uint32_t pos = 6 + 512;
    int c;
    *(uint16_t*)o = 0;
    *(uint16_t*)(o + 2) = 256;
    *(uint16_t*)(o + 4) = h < 8 ? 8 : h;
    for (c = 0; c < 256; c++) {
        *(uint16_t*)(o + 6 + 2 * c) = (uint16_t)pos;
        if ((c < 0x20 || c == 0x7f) && c < cnt) {
            uint16_t so = *(const uint16_t*)(f + 6 + 2 * c);
            uint8_t w = f[so], hh = f[so + 1];
            uint32_t n = 2 + (uint32_t)((w + 7) / 8) * hh;
            if (so + n > len) n = 2;
            memcpy(o + pos, f + so, n);
            if (n == 2) { o[pos] = 0; o[pos + 1] = 1; o[pos + 2] = 0; n = 3; }
            pos += n;
        } else if (c >= 0x20 && c < 0x7f) {
            int g = g_code2g[c] ? g_code2g[c] - 1 : -1, r;
            o[pos] = ASCW; o[pos + 1] = 8;
            for (r = 0; r < 8; r++) o[pos + 2 + r] = g >= 0 ? g_gl[g].m[r] : 0;
            pos += 10;
        } else if (IS_LEAD(c)) {
            o[pos] = 0; o[pos + 1] = 1; o[pos + 2] = 0;
            pos += 3;
        } else if (IS_TRAIL(c)) {
            o[pos] = JPW; o[pos + 1] = 8;
            memset(o + pos + 2, 0, 8);
            pos += 10;
        } else {
            o[pos] = 0; o[pos + 1] = 1; o[pos + 2] = 0;
            pos += 3;
        }
    }
    *outn = pos;
    return o;
}

/* ------------------------------------------------------------ ファイル */
typedef FILE *(__cdecl *fopen_t)(const char *, const char *);
static fopen_t real_fopen;
static uint8_t *read_all(const char *path, uint32_t *len)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n, got;
    uint8_t *b;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    n = GetFileSize(h, NULL);
    b = (uint8_t*)malloc(n ? n : 1);
    if (!ReadFile(h, b, n, &got, NULL) || got != n) { CloseHandle(h); free(b); return NULL; }
    CloseHandle(h);
    *len = n;
    return b;
}
static int write_all(const char *path, const uint8_t *b, uint32_t n)
{
    char tmp[MAX_PATH];
    HANDLE h;
    DWORD w;
    wsprintfA(tmp, "%s.tmp", path);
    h = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!WriteFile(h, b, n, &w, NULL) || w != n) { CloseHandle(h); return 0; }
    CloseHandle(h);
    DeleteFileA(path);
    return MoveFileA(tmp, path);
}
static const char *base_name(const char *p)
{
    const char *b = p, *q;
    for (q = p; *q; q++) if (*q == '\\' || *q == '/' || *q == ':') b = q + 1;
    return b;
}
static void dir_of(const char *p, char *d)
{
    const char *b = base_name(p);
    int n = (int)(b - p);
    memcpy(d, p, n);
    d[n] = 0;
}
static int file_exists(const char *p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }
/* そのフォルダの作品（インタプリタのファイルで見分ける） */
static const game_t *game_of_dir(const char *dir)
{
    char p[MAX_PATH];
    int i;
    for (i = 0; i < (int)NGAMES; i++) {
        wsprintfA(p, "%s%s", dir, GAMES[i].exe);
        if (GAMES[i].mark) { char mk[MAX_PATH]; wsprintfA(mk, "%s%s", dir, GAMES[i].mark); if (!file_exists(mk)) continue; }
        if (file_exists(p) && (msec_of(GAMES[i].id) || sec_of(g_ssec, g_nssec, GAMES[i].id) || sec_of(g_xsec, g_nxsec, GAMES[i].id))) return &GAMES[i];
    }
    return NULL;
}

/* ------------------------------------------------------------ RESOURCE.MAP / RESOURCE.000 の写し
 * 表の形（SCI1.1）: 型の見出し {u8 型, u16 位置} … {0xFF, u16 終わり}、各項目 {u16 番号, u32 (巻 << 28) | 位置} の 6 バイト
 * 巻の中のリソース: u8 型, u16 番号, u16 圧縮後の長さ, u16 長さ, u16 圧縮の方式, 中身 */
/* ------------------------------------------------------------ heap の文字列（'H' 節）
 * 'H': 作品名[4], u32 件数, {u16 番号, u16 位置, u32 元の文字列の crc, u16 長さ, 本文}（番号の順）
 * 訳が元の長さに収まればその場に書く。収まらなければ heap の末尾に足し、参照（再配置表の項目と、
 * スクリプトの lofsa / lofss の 16 ビットの引数）をそこへ向け直す。元の文字列の crc が違えば何もしない */
static const uint8_t *hsec_of(const char *id)
{
    int i;
    for (i = 0; i < g_nhsec; i++) if (!memcmp(g_hsec[i], id, strlen(id)) && g_hsec[i][strlen(id)] == 0) return g_hsec[i];
    return NULL;
}
/* 番号 n の項目の最初（無ければ NULL）と件数 */
static const uint8_t *heap_ents(const uint8_t *hs, uint16_t n, int *cnt)
{
    uint32_t c, i;
    const uint8_t *q, *first = NULL;
    *cnt = 0;
    if (!hs) return NULL;
    c = *(const uint32_t*)(hs + 4);
    q = hs + 8;
    for (i = 0; i < c; i++) {
        if (*(const uint16_t*)q == n) { if (!first) first = q; (*cnt)++; }
        q += 10 + *(const uint16_t*)(q + 8);
    }
    return first;
}
/* heap の文字列を訳に替える。訳が元に収まらなければ、再配置表の前に足して（表は後ろへずらす。
 * インタプリタはロードの後、表から後ろを捨てるので、末尾に足すと消える）、再配置表の項目と
 * スクリプトの lofsa / lofss（0x72 / 0x74）の引数を向け直す */
static uint8_t *patch_heap(const uint8_t *h, uint32_t hn, uint8_t *s, uint32_t sn, const uint8_t *ent, int cnt, uint32_t *outn)
{
    uint8_t *o, *add;
    uint32_t rt, rc, i, an = 0, tl;
    int k;
    if (hn < 4) return NULL;
    rt = *(const uint16_t*)h;
    rc = rt + 2 <= hn ? *(const uint16_t*)(h + rt) : 0;
    if (rt + 2 + rc * 2 > hn || (rt & 1)) return NULL;
    tl = hn - rt;
    o = (uint8_t*)malloc(hn + 65536);
    add = (uint8_t*)malloc(65536);
    memcpy(o, h, hn);
    for (k = 0; k < cnt; k++, ent += 10 + *(const uint16_t*)(ent + 8)) {
        uint16_t off = *(const uint16_t*)(ent + 2), jl = *(const uint16_t*)(ent + 8);
        uint32_t crc = *(const uint32_t*)(ent + 4), ol = 0, pos;
        const uint8_t *ja = ent + 10;
        if (off >= rt) continue;
        while (off + ol < hn && h[off + ol]) ol++;
        if (crc32(h + off, ol) != crc) { dbg("heap: string at %04x differs\n", off); continue; }
        if (jl <= ol) { memcpy(o + off, ja, jl); memset(o + off + jl, 0, ol - jl); continue; }
        if (rt + an + jl + 2 + tl > 0xfff0) continue;
        pos = rt + an;
        memcpy(add + an, ja, jl); add[an + jl] = 0;
        an += jl + 1;
        if (an & 1) add[an++] = 0;
        for (i = 0; i < rc; i++) {
            uint16_t at = *(const uint16_t*)(h + rt + 2 + i * 2);
            if (at + 2u <= rt && *(const uint16_t*)(h + at) == off) *(uint16_t*)(o + at) = (uint16_t)pos;
        }
        for (i = 1; i + 2 <= sn; i++)
            if ((s[i - 1] == 0x72 || s[i - 1] == 0x74) && *(const uint16_t*)(s + i) == off) *(uint16_t*)(s + i) = (uint16_t)pos;
    }
    if (an) {
        memcpy(o + rt + an, h + rt, tl);
        memcpy(o + rt, add, an);
        *(uint16_t*)o = (uint16_t)(rt + an);
    }
    free(add);
    *outn = hn + an;
    return o;
}
/* 巻の中のリソース（t, n）を展開して返す */
static uint8_t *vol_get(const uint8_t *map, uint32_t mn, const uint8_t *vol, uint32_t vn, uint8_t t, uint16_t n, uint32_t *len)
{
    uint32_t p = 0;
    while (p + 3 <= mn && map[p] != 0xff) {
        uint16_t o = *(const uint16_t*)(map + p + 1), e = *(const uint16_t*)(map + p + 4);
        uint32_t q;
        if (map[p] == t)
            for (q = o; q + MSTEP <= e; q += MSTEP) {
                uint32_t ent = ment_get(map, q), off = ent & 0x0fffffffu;
                if (*(const uint16_t*)(map + q) != n || (ent >> 28) || off + 9 > vn) continue;
                {
                    uint16_t pl = *(const uint16_t*)(vol + off + 3), ul = *(const uint16_t*)(vol + off + 5), me = *(const uint16_t*)(vol + off + 7);
                    uint8_t *raw = (uint8_t*)malloc(ul + 16);
                    int got = -1;
                    if (off + 9 + pl <= vn) {
                        if (me == 0) { memcpy(raw, vol + off + 9, ul); got = ul; }
                        else if (me >= 18 && me <= 20) got = blast_mem(vol + off + 9, pl, raw, ul);
                    }
                    if (got != ul) { free(raw); return NULL; }
                    *len = ul;
                    return raw;
                }
            }
        p += 3;
    }
    return NULL;
}
/* パッチファイル（<番号>.HEP / .SCR）の中身（2 バイトの見出しを除く） */
static uint8_t *pfile_get(const char *dir, uint16_t n, const char *ext, uint8_t t, uint32_t *len)
{
    char p[MAX_PATH];
    uint32_t fn;
    uint8_t *b, *o;
    wsprintfA(p, "%s%u.%s", dir, n, ext);
    b = read_all(p, &fn);
    if (!b) return NULL;
    if (fn < 2 || b[0] != t || 2u + b[1] > fn) { free(b); return NULL; }
    o = (uint8_t*)malloc(fn);
    *len = fn - 2 - b[1];
    memcpy(o, b + 2 + b[1], *len);
    free(b);
    return o;
}

/* 表の (t, n) の項目の位置（nm の中）。無ければ 0 */
static uint32_t map_ent(const uint8_t *map, uint32_t mn, uint8_t t, uint16_t n)
{
    uint32_t p = 0;
    while (p + 3 <= mn && map[p] != 0xff) {
        uint16_t o = *(const uint16_t*)(map + p + 1), e = *(const uint16_t*)(map + p + 4);
        uint32_t q;
        if (map[p] == t)
            for (q = o; q + MSTEP <= e; q += MSTEP)
                if (*(const uint16_t*)(map + q) == n && !(ment_get(map, q) >> 28)) return q;
        p += 3;
    }
    return 0;
}
/* 手を入れたリソースを、パッチファイルの写し（元がパッチファイルのとき）か巻の末尾に置く */
static void put_res(const char *gd, uint32_t key, uint8_t t, uint16_t n, const uint8_t *b, uint32_t bn, int as_file,
                    uint8_t *nv, uint32_t *nvn, uint32_t cap, uint8_t *nm, uint32_t mn)
{
    if (as_file) {
        char p[MAX_PATH];
        uint8_t *fb = (uint8_t*)malloc(bn + 2);
        fb[0] = t; fb[1] = 0;
        memcpy(fb + 2, b, bn);
        wsprintfA(p, "%s\\%08X_%u.%s", gd, key, n, t == 0x91 ? "HEP" : "SCR");
        write_all(p, fb, bn + 2);
        free(fb);
    } else {
        uint32_t q = map_ent(nm, mn, t, n);
        if (!q || bn >= 0xfff0 || *nvn + 10 + bn >= cap) return;
        if (g_m5 && (*nvn & 1)) nv[(*nvn)++] = 0;       /* 5 バイトの表は偶数の位置しか指せない */
        nv[*nvn] = t;
        *(uint16_t*)(nv + *nvn + 1) = n;
        *(uint16_t*)(nv + *nvn + 3) = (uint16_t)bn;
        *(uint16_t*)(nv + *nvn + 5) = (uint16_t)bn;
        *(uint16_t*)(nv + *nvn + 7) = 0;
        memcpy(nv + *nvn + 9, b, bn);
        ment_set(nm, q, *nvn);
        *nvn += 9 + bn;
    }
}
static void build_heaps(const char *dir, const char *gd, uint32_t key, const game_t *gm, const uint8_t *map, uint32_t mn,
                        const uint8_t *vol, uint32_t vn, uint8_t *nv, uint32_t *nvn, uint32_t cap, uint8_t *nm)
{
    const uint8_t *hs = hsec_of(gm->id), *q;
    uint32_t c, i;
    int last = -1;
    if (!hs) return;
    c = *(const uint32_t*)(hs + 4);
    q = hs + 8;
    for (i = 0; i < c; i++, q += 10 + *(const uint16_t*)(q + 8)) {
        uint16_t n = *(const uint16_t*)q;
        uint32_t hn = 0, sn = 0, nn = 0;
        uint8_t *h, *sc, *nh;
        int hf = 1, sf = 1, cnt;
        const uint8_t *e;
        if (n == last) continue;
        last = n;
        e = heap_ents(hs, n, &cnt);
        h = pfile_get(dir, n, "HEP", 0x91, &hn);
        if (!h) { hf = 0; h = vol_get(map, mn, vol, vn, 0x91, n, &hn); }
        sc = pfile_get(dir, n, "SCR", 0x82, &sn);
        if (!sc) { sf = 0; sc = vol_get(map, mn, vol, vn, 0x82, n, &sn); }
        if (h && sc && (nh = patch_heap(h, hn, sc, sn, e, cnt, &nn)) != NULL) {
            put_res(gd, key, 0x91, n, nh, nn, hf, nv, nvn, cap, nm, mn);
            put_res(gd, key, 0x82, n, sc, sn, sf, nv, nvn, cap, nm, mn);
            free(nh);
        } else dbg("heap %u: not found\n", n);
        free(h); free(sc);
    }
}

static int g_built;
static char g_mapcopy[MAX_PATH], g_volcopy[MAX_PATH], g_mmapcopy[MAX_PATH], g_mvolcopy[MAX_PATH];
/* QG3: メッセージだけの表と巻（MESSAGE.MAP / RESOURCE.MSG）の写し。訳のあるメッセージを巻の末尾に足す */
static int build_msgvol(const char *dir, const char *gd, uint32_t key, const game_t *gm)
{
    char mp[MAX_PATH], vp[MAX_PATH];
    uint8_t *map, *vol, *nv, *nm;
    uint32_t mn, vn, nvn, cap, p;
    const uint8_t *ms = msec_of(gm->id);
    int ok;
    wsprintfA(mp, "%sMESSAGE.MAP", dir);
    wsprintfA(vp, "%sRESOURCE.MSG", dir);
    map = read_all(mp, &mn);
    vol = read_all(vp, &vn);
    if (!map || !vol) { free(map); free(vol); return 0; }
    wsprintfA(g_mmapcopy, "%s\\%08X_%u_MESSAGE.MAP", gd, key, mn);
    wsprintfA(g_mvolcopy, "%s\\%08X_%u_RESOURCE.MSG", gd, key, vn);
    if (file_exists(g_mmapcopy) && file_exists(g_mvolcopy)) { free(map); free(vol); return 1; }
    cap = vn * 4 + 4u * 1024 * 1024;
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
        if (t == 0x8f)
            for (q = o; q + MSTEP <= e; q += MSTEP) {
                uint16_t num = *(const uint16_t*)(map + q);
                uint32_t off = ment_get(map, q), rl = 0;
                uint8_t *res = NULL;
                if (!msg_of(ms, num) || off + 9 > vn) continue;
                {
                    uint16_t pl = *(const uint16_t*)(vol + off + 3), ul = *(const uint16_t*)(vol + off + 5), me = *(const uint16_t*)(vol + off + 7);
                    uint8_t *raw = (uint8_t*)malloc(ul + 16);
                    int got = -1;
                    if (off + 9 + pl <= vn) {
                        if (me == 0) { memcpy(raw, vol + off + 9, ul); got = ul; }
                        else if (me >= 18 && me <= 20) got = blast_mem(vol + off + 9, pl, raw, ul);
                    }
                    if (got == ul) res = make_msg(raw, ul, msg_of(ms, num), &rl);
                    else dbg("msg %u: cannot unpack (method %u)\n", num, me);
                    free(raw);
                }
                if (res && rl < 0xfff0 && nvn + 10 + rl < cap) {
                    if (nvn & 1) nv[nvn++] = 0;
                    nv[nvn] = t;
                    *(uint16_t*)(nv + nvn + 1) = num;
                    *(uint16_t*)(nv + nvn + 3) = (uint16_t)rl;
                    *(uint16_t*)(nv + nvn + 5) = (uint16_t)rl;
                    *(uint16_t*)(nv + nvn + 7) = 0;
                    memcpy(nv + nvn + 9, res, rl);
                    ment_set(nm, q, nvn);
                    nvn += 9 + rl;
                }
                free(res);
            }
        p += 3;
    }
    ok = write_all(g_mvolcopy, nv, nvn) && write_all(g_mmapcopy, nm, mn);
    dbg("messages built %s (%u -> %u)\n", g_mvolcopy, vn, nvn);
    free(nv); free(nm); free(map); free(vol);
    return ok;
}
static void load_fonts_from(const uint8_t *map, uint32_t mn, const uint8_t *vol, uint32_t vn)
{
    uint32_t p = 0;
    while (p + 3 <= mn && map[p] != 0xff) {
        uint8_t t = map[p];
        uint16_t o = *(const uint16_t*)(map + p + 1), e = *(const uint16_t*)(map + p + 4);
        uint32_t q;
        if (t == 0x87)
            for (q = o; q + MSTEP <= e; q += MSTEP) {
                uint16_t num = *(const uint16_t*)(map + q);
                uint32_t off = ment_get(map, q) & 0x0fffffffu;
                if (off + 9 <= vn && vol[off + 7] == 0 && vol[off + 8] == 0) {
                    uint16_t ul = *(const uint16_t*)(vol + off + 5);
                    if (off + 9 + ul <= vn) font_w_set(num, vol + off + 9, ul);
                }
            }
        p += 3;
    }
}
static int build_resources(const char *dir, const game_t *gm)
{
    char mp[MAX_PATH], vp[MAX_PATH], gd[MAX_PATH];
    uint8_t *map, *vol, *nv = NULL, *nm = NULL;
    uint32_t mn, vn, nvn, cap, p;
    const uint8_t *ms = msec_of(gm->id);
    uint32_t key = g_blob_crc;
    if (g_built) return g_built > 0;
    g_built = -1;
    g_m5 = gm->m5;
    wsprintfA(mp, "%sRESOURCE.MAP", dir);
    wsprintfA(vp, "%sRESOURCE.000", dir);
    map = read_all(mp, &mn);
    vol = read_all(vp, &vn);
    if (!map || !vol) { free(map); free(vol); return 0; }
    wsprintfA(gd, "%s\\%s", g_dir, gm->id);
    CreateDirectoryA(gd, NULL);
    wsprintfA(g_mapcopy, "%s\\%08X_%u_RESOURCE.MAP", gd, key, mn);
    wsprintfA(g_volcopy, "%s\\%08X_%u_RESOURCE.000", gd, key, vn);
    if (file_exists(g_mapcopy) && file_exists(g_volcopy) && (!gm->msgvol || build_msgvol(dir, gd, key, gm))) {
        uint32_t a, b;
        uint8_t *m2 = read_all(g_mapcopy, &a), *v2 = read_all(g_volcopy, &b);
        if (m2 && v2) load_fonts_from(m2, a, v2, b);
        free(m2); free(v2); free(map); free(vol);
        g_built = 1;
        dbg("resources cached %s\n", g_volcopy);
        return 1;
    }
    {   /* 前の版の写しを消す */
        char pat[MAX_PATH], old[MAX_PATH];
        WIN32_FIND_DATAA fd;
        HANDLE fh;
        wsprintfA(pat, "%s\\????????_*_RESOURCE.*", gd);
        fh = FindFirstFileA(pat, &fd);
        if (fh != INVALID_HANDLE_VALUE) {
            do { wsprintfA(old, "%s\\%s", gd, fd.cFileName); DeleteFileA(old); } while (FindNextFileA(fh, &fd));
            FindClose(fh);
        }
        wsprintfA(pat, "%s\\????????_*.?EP", gd);
        fh = FindFirstFileA(pat, &fd);
        if (fh != INVALID_HANDLE_VALUE) {
            do { wsprintfA(old, "%s\\%s", gd, fd.cFileName); DeleteFileA(old); } while (FindNextFileA(fh, &fd));
            FindClose(fh);
        }
        wsprintfA(pat, "%s\\????????_*_MESSAGE.MAP", gd);
        fh = FindFirstFileA(pat, &fd);
        if (fh != INVALID_HANDLE_VALUE) {
            do { wsprintfA(old, "%s\\%s", gd, fd.cFileName); DeleteFileA(old); } while (FindNextFileA(fh, &fd));
            FindClose(fh);
        }
        wsprintfA(pat, "%s\\????????_*.SCR", gd);
        fh = FindFirstFileA(pat, &fd);
        if (fh != INVALID_HANDLE_VALUE) {
            do { wsprintfA(old, "%s\\%s", gd, fd.cFileName); DeleteFileA(old); } while (FindNextFileA(fh, &fd));
            FindClose(fh);
        }
    }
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
        if (t == 0x87 || t == 0x8f)
            for (q = o; q + MSTEP <= e; q += MSTEP) {
                uint16_t num = *(const uint16_t*)(map + q);
                uint32_t ent = ment_get(map, q), off = ent & 0x0fffffffu, rl = 0;
                const uint8_t *res = NULL;
                uint8_t *tmp = NULL;
                if (ent >> 28) continue;                         /* 別の巻（この作品には無い） */
                if (off + 9 <= vn && (t == 0x87 || msg_of(ms, num))) {
                    uint16_t pl = *(const uint16_t*)(vol + off + 3), ul = *(const uint16_t*)(vol + off + 5), me = *(const uint16_t*)(vol + off + 7);
                    uint8_t *raw = (uint8_t*)malloc(ul + 16);
                    int got = -1;
                    if (off + 9 + pl <= vn) {
                        if (me == 0) { memcpy(raw, vol + off + 9, ul); got = ul; }
                        else if (me >= 18 && me <= 20) got = blast_mem(vol + off + 9, pl, raw, ul);
                    }
                    if (got == ul) {
                        tmp = t == 0x87 ? build_font(raw, ul, &rl) : make_msg(raw, ul, msg_of(ms, num), &rl);
                        res = tmp;
                    } else dbg("res %02x %u: cannot unpack (method %u)\n", t, num, me);
                    free(raw);
                }
                if (res && rl < 0xfff0 && nvn + 10 + rl < cap && nvn < 0x0fffffffu) {
                    if (g_m5 && (nvn & 1)) nv[nvn++] = 0;
                    nv[nvn] = t;
                    *(uint16_t*)(nv + nvn + 1) = num;
                    *(uint16_t*)(nv + nvn + 3) = (uint16_t)rl;
                    *(uint16_t*)(nv + nvn + 5) = (uint16_t)rl;
                    *(uint16_t*)(nv + nvn + 7) = 0;
                    memcpy(nv + nvn + 9, res, rl);
                    ment_set(nm, q, nvn);
                    if (t == 0x87) font_w_set(num, res, rl);
                    nvn += 9 + rl;
                }
                free(tmp);
            }
        p += 3;
    }
    build_heaps(dir, gd, key, gm, map, mn, vol, vn, nv, &nvn, cap, nm);
    if (gm->msgvol && !build_msgvol(dir, gd, key, gm)) dbg("messages: build failed\n");
    if (!write_all(g_volcopy, nv, nvn) || !write_all(g_mapcopy, nm, mn)) { free(nv); free(nm); free(map); free(vol); return 0; }
    free(nv); free(nm); free(map); free(vol);
    g_built = 1;
    dbg("resources built %s (%u -> %u)\n", g_volcopy, vn, nvn);
    return 1;
}
#include "sci0.inc"

/* <番号>.MSG（パッチファイル: u8 型 0x8F, u8 追加の見出しの長さ, 中身）の写し */
static const char *msg_patch_path(const char *orig, const game_t *gm, char *buf)
{
    const char *bn = base_name(orig);
    uint32_t on, nl;
    const uint8_t *ent;
    uint8_t *b, *o, *nb;
    int n = atoi(bn);
    ent = msg_of(msec_of(gm->id), (uint16_t)n);
    if (!ent) return NULL;
    b = read_all(orig, &on);
    if (!b || on < 2 || b[0] != 0x8f || 2u + b[1] > on) { free(b); return NULL; }
    wsprintfA(buf, "%s\\%s\\%08X_%u_%s", g_dir, gm->id, g_blob_crc, on, bn);
    if (!file_exists(buf)) {
        o = make_msg(b + 2 + b[1], on - 2 - b[1], ent, &nl);
        if (!o) { free(b); return NULL; }
        nb = (uint8_t*)malloc(nl + 2);
        nb[0] = 0x8f; nb[1] = 0;
        memcpy(nb + 2, o, nl);
        free(o);
        if (!write_all(buf, nb, nl + 2)) { free(nb); free(b); return NULL; }
        free(nb);
    }
    free(b);
    return buf;
}

/* ------------------------------------------------------------ インタプリタへの差し込み */
static uint16_t g_v_port, g_v_x, g_v_y, g_v_tfonts;   /* DS の中の変数: thePort, 描く字の x, y, textFonts 表 */
static uint8_t g_lead;
#define PAT(...) static const short __VA_ARGS__
static int find_pat(const uint8_t *b, uint32_t n, const short *pat, int len, uint32_t from, uint32_t to)
{
    uint32_t k;
    int j, hit = -1, cnt = 0;
    if (to > n) to = n;
    for (k = from; k + len <= to; k++) {
        for (j = 0; j < len; j++) if (pat[j] >= 0 && b[k + j] != (uint8_t)pat[j]) break;
        if (j == len) { hit = (int)k; cnt++; }
    }
    return cnt == 1 ? hit : -1;
}

#ifdef QF_TEST
/* 描いた字を続きごとにまとめ、英字が 3 つ続くものを drawn.txt に（同じものは 1 回） */
static char g_dr[512];
static int g_drn, g_drx = -9999, g_dry = -9999;
static uint32_t g_dr_seen[8192];
static void drawn_flush(void)
{
    int i, run = 0, eng = 0;
    uint32_t h = 2166136261u, k;
    if (!g_drn) return;
    g_dr[g_drn] = 0;
    for (i = 0; i < g_drn; i++) {
        uint8_t c = (uint8_t)g_dr[i];
        h = (h ^ c) * 16777619u;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) { if (++run >= 3) eng = 1; } else run = 0;
    }
    g_drn = 0;
    if (!eng) return;
    for (k = h % 8192; g_dr_seen[k]; k = (k + 1) % 8192) if (g_dr_seen[k] == (h | 1)) return;
    g_dr_seen[k] = h | 1;
    {
        char p[MAX_PATH];
        FILE *f;
        wsprintfA(p, "%s\\drawn.txt", g_tdir);
        if ((f = fopen(p, "ab")) != NULL) { fwrite(g_dr, 1, strlen(g_dr), f); fputc('\n', f); fclose(f); }
    }
}
static void drawn_add(uint8_t c, int x, int y, int w)
{
    if (y != g_dry || x != g_drx) { if (g_drn && y == g_dry && x > g_drx && x - g_drx < 12) g_dr[g_drn++] = ' '; else drawn_flush(); }
    if (g_drn < 500) g_dr[g_drn++] = (char)c;
    g_drx = x + w; g_dry = y;
}
#endif
/* StdChar の「shl bx,1 / add si,es:[bx+si+6]」の代わり。es:si = 字体, bx = 字 */
static int g_sci32;
static uint32_t __cdecl cb_char32(void);
static uint32_t __cdecl cb_longest32(void);
static uint32_t __cdecl cb_char(void)
{
    if (g_sci32) return cb_char32();
    {
    uint32_t es = PHYS_ES, ds = PHYS_DS;
    uint16_t bx = R_BX, si = R_SI, at = (uint16_t)(R_IP - 4);
    uint8_t c = (uint8_t)bx;
    if (g_sci0) { g_pk_ds = ds; pk_drawn(c); }
    uint16_t go = rw(es + (uint16_t)(si + 6 + 2 * c));
    int x = (int16_t)rw(ds + g_v_x), y;
    if (g_sci0) { uint16_t port = rw(ds + g_v_port); y = (int16_t)rw(ds + (uint16_t)(port + 0x12)) + (int16_t)rw(ds + (uint16_t)(port + 6)); }
    else y = (int16_t)rw(ds + g_v_y);
#ifdef QF_TEST
    drawn_add(c, x, y, rb(es + (uint16_t)(si + go)));
#endif
    if (IS_LEAD(c)) g_lead = c;
    else if (IS_TRAIL(c)) {
        int g = glyph_of(g_lead ? g_lead : 0x80, c), r;
        if (g >= 0) {
            for (r = 0; r < 8; r++) wb(es + (uint16_t)(si + go + 2 + r), g_gl[g].m[r]);
            rec_add(x, y, (uint32_t)g);
        }
        g_lead = 0;
    } else {
        if (c >= 0x20 && c < 0x7f && g_code2g[c]) rec_add(x, y, (uint32_t)(g_code2g[c] - 1));
        g_lead = 0;
    }
    SET16(3, (uint16_t)(bx << 1));
    SET16(6, (uint16_t)(si + go));
    SET16(8, at + 6);
    return 0;
    }
}

/* ------------------------------------------------------------ 折り返し（GetLongest の作り直し）
 * GetLongest(char **str, int maxWidth, int font): 1 行に入る字数を返し、*str を次の行の頭へ進める。
 * 元の処理と同じく、空白・改行・NUL で切る。加えて日本語の字の間でも切れる（禁則を見る） */
static uint16_t g_gl_ret;          /* retf の位置（関数の頭からの差） */
static int width_of(uint32_t ds, uint16_t s, int cnt, uint16_t deffont)
{
    uint16_t port = rw(ds + g_v_port), fn = rw(ds + (uint16_t)(port + 0x18));
    const fontw_t *f = font_w(fn);
    int w = 0;
    while (cnt > 0) {
        uint8_t c = rb(ds + s);
        s++; cnt--;
        if (c == '|' && cnt > 0 && !g_sci0) {
            uint8_t d = rb(ds + s);
            if (d == '|') { if (f) w += f->w['|']; s++; cnt--; continue; }
            if (d == 'f' && cnt > 1) {
                uint16_t n = 0;
                int any = 0;
                s++; cnt--;
                while (cnt > 0) {
                    uint8_t e = rb(ds + s);
                    if (e >= '0' && e <= '9') { n = (uint16_t)(n * 10 + (e - '0')); any = 1; s++; cnt--; continue; }
                    break;
                }
                f = font_w(any ? rw(ds + (uint16_t)(g_v_tfonts + 2 * n)) : deffont);     /* 番号は textFonts 表の添え字 */
            }
            while (cnt > 0 && rb(ds + s) != '|') { s++; cnt--; }
            if (cnt > 0) { s++; cnt--; }
            continue;
        }
        if (f) w += f->w[c];
    }
    return w;
}
static int jp_kin_at(uint32_t a)
{
    uint8_t c = rb(a), t = rb(a + 1);
    int g;
    if (!IS_LEAD(c) || !IS_TRAIL(t)) return 0;
    g = glyph_of(c, t);
    return g >= 0 ? g_gl[g].kin : 0;
}
/* s の字の前で切ってよいか（日本語の字の間、英字と日本語の境目） */
static int break_before(uint32_t ds, uint16_t s, uint16_t start)
{
    uint8_t c = rb(ds + s), p, pp;
    if (s <= start + 1) return 0;
    p = rb(ds + (uint16_t)(s - 1));
    pp = rb(ds + (uint16_t)(s - 2));
    if (IS_LEAD(c)) {
        if (jp_kin_at(ds + s) & 1) return 0;                          /* 行頭に置かない字 */
        if (IS_TRAIL(p) && IS_LEAD(pp)) return !(jp_kin_at(ds + (uint16_t)(s - 2)) & 2);
        if (p > 0x20 && p < 0x7f) return p != '(' && p != '"' && p != '\'' && p != '[';
        return 0;
    }
    if (c > 0x20 && c < 0x7f && IS_TRAIL(p) && IS_LEAD(pp)) {          /* 日本語の後ろの英字 */
        if (c == '.' || c == ',' || c == '!' || c == '?' || c == ')' || c == ':' || c == ';' || c == '"' || c == '\'' || c == ']') return 0;
        return !(jp_kin_at(ds + (uint16_t)(s - 2)) & 2);
    }
    return 0;
}
static uint32_t __cdecl cb_longest(void)
{
    if (g_sci32) return cb_longest32();
    {
    uint32_t ds = PHYS_DS, ss = PHYS_SS;
    uint16_t sp = R_SP, at = (uint16_t)(R_IP - 4);
    uint16_t pp = rw(ss + (uint16_t)(sp + 4));
    int maxw = (int16_t)rw(ss + (uint16_t)(sp + 6));
    uint16_t deff = rw(ss + (uint16_t)(sp + 8));
    uint16_t start = rw(ds + pp), s = start, last = start;
    int count = 0, brk = 0, ret;
    for (;;) {
        uint8_t c = rb(ds + s);
        if (c == 0x0d || c == 0x0a) {
            if (c == 0x0d && rb(ds + (uint16_t)(s + 1)) == 0x0a) s++;
            else if (c == 0x0a && rb(ds + (uint16_t)(s + 1)) == 0x0d && rb(ds + (uint16_t)(s + 2)) != 0x0a) s++;
            if (brk && width_of(ds, start, count, deff) > maxw) { ww(ds + pp, last); ret = brk; }
            else { ww(ds + pp, (uint16_t)(s + 1)); ret = count; }
            break;
        }
        if (c == 0) {
            if (brk && width_of(ds, start, count, deff) > maxw) { ww(ds + pp, last); ret = brk; }
            else { ww(ds + pp, s); ret = count; }
            break;
        }
        if (c == ' ') {
            if (width_of(ds, start, count, deff) > maxw) {
                uint16_t q = last;
                while (rb(ds + q) == ' ') q++;
                ww(ds + pp, q);
                ret = brk;
                break;
            }
            last = (uint16_t)(s + 1);
            brk = count;
        } else if (count > 0 && break_before(ds, s, start)) {
            if (brk && width_of(ds, start, count, deff) > maxw) { ww(ds + pp, last); ret = brk; break; }
            last = s;
            brk = count;
        }
        count++; s++;
        if (!brk && width_of(ds, start, count, deff) > maxw) {
            count--;
            if (count > 0 && IS_LEAD(rb(ds + (uint16_t)(start + count - 1)))) count--;    /* 2 バイトの字を割らない */
            if (count <= 0) count = 1;
            ww(ds + pp, (uint16_t)(start + count));
            ret = count;
            break;
        }
    }
    SET16(0, (uint16_t)ret);
    SET16(8, (uint16_t)(at + g_gl_ret));       /* 関数の retf へ */
    return 0;
    }
}

#define NCB 2
static int g_cb_base = -1;
enum { CB_CHAR, CB_LONGEST };
static int pick_callbacks(void)
{
    uint32_t *tab = (uint32_t*)A_CB_HANDLERS;
    int b, i;
    if (g_cb_base >= 0) return 1;
    for (b = 0x60; b + NCB <= 0x100; b++) {
        for (i = 0; i < NCB; i++) if (tab[b + i] != A_CB_ILLEGAL) break;
        if (i == NCB) break;
    }
    if (b + NCB > 0x100) { dbg("no free callback slots\n"); return 0; }
    g_cb_base = b;
    dbg("callbacks %02x-%02x\n", b, b + NCB - 1);
    return 1;
}
static int install_callbacks(void)
{
    uint32_t *tab = (uint32_t*)A_CB_HANDLERS;
    static const void *fn[NCB] = {cb_char, cb_longest};
    int i;
    if (!pick_callbacks()) return 0;
    for (i = 0; i < NCB; i++) tab[g_cb_base + i] = (uint32_t)(uintptr_t)fn[i];
    return 1;
}
static void put_cb(uint8_t *p, int k) { p[0] = 0xfe; p[1] = 0x38; p[2] = (uint8_t)(g_cb_base + k); p[3] = 0; }
#define IS32(gm) (!strcmp((gm)->id, "QG4"))
#include "sci32.inc"

/* SCI1.1 の 16 ビットのインタプリタ（QG1 VGA の SCIDHUV.EXE）。成功で 1 */
static int patch_interp(uint8_t *b, uint32_t n)
{
    /* StdChar の頭: push si/di/es; mov [ch],ax; mov si,[thePort]; ...; mov [y],di; ...; mov [x],bx */
    PAT(P_SC_HEAD[]) = {0x56,0x57,0x06,0xa3,-1,-1,0x8b,0x36,-1,-1,0x8b,0x54,0x1c,0x8b,0x5c,0x1a,0x89,0x1e,-1,-1,
                        0x8b,0x7c,0x12,0x03,0x7c,0x06,0x89,0x3e,-1,-1,0xd1,0xe7,0x8b,0xbd,-1,-1,0x8b,0x5c,0x14,0x03,0x5c,0x08,0x89,0x1e,-1,-1};
    /* 字の範囲を確かめた後: shl bx,1; add si,es:[bx+si+6]; mov al,es:[si] */
    PAT(P_SC_HOOK[]) = {0x26,0x3b,0x5c,0x02,0x72,0x03,0xe9,-1,-1,0x26,0x3b,0x1c,0x73,0x03,0xe9,-1,-1,0xd1,0xe3,0x26,0x03,0x70,0x06,0x26,0x8a,0x04};
    PAT(P_GL[]) = {0x55,0x8b,0xec,0x83,0xec,0x0a,0x56,0xc7,0x46,0xf8,0x00,0x00,0xc7,0x46,0xf6,0x00,0x00,0x8b,0x5e,0x06,0x8b,0x07,0x89,0x46,0xfc,0x89,0x46,0xfa};
    PAT(P_GL_END[]) = {0x5e,0x8b,0xe5,0x5d,0xcb};
    /* RTextWidth の |f番号| : shl bx,1; mov bx,[bx+textFonts] */
    PAT(P_TF[]) = {0x3c,0x39,0x77,0x05,0x83,0xf9,0x01,0x77,0xe2,0xd1,0xe3,0x8b,0x9f,-1,-1};
    /* QG3 の StdChar: push bp; mov bp,sp; add sp,-0c; push si/di/es; mov [bp-0a],ax; mov si,[thePort]; ...（字はスタックに置く） */
    PAT(P_SC_HEAD2[]) = {0x55,0x8b,0xec,0x83,0xc4,0xf4,0x56,0x57,0x06,0x89,0x46,0xf6,0x8b,0x36,-1,-1,0x8b,0x54,0x1c,0x8b,0x5c,0x1a,0x89,0x5e,0xf8,
                         0x8b,0x7c,0x12,0x03,0x7c,0x06,0x89,0x3e,-1,-1,0xd1,0xe7,0x8b,0xbd,-1,-1,0x8b,0x5c,0x14,0x03,0x5c,0x08,0x89,0x1e,-1,-1};
    uint32_t hdr;
    int h, h2 = -1, k, g, e, tf;
    if (n < 0x400 || b[0] != 'M' || b[1] != 'Z' || !pick_callbacks()) return 0;
    hdr = (uint32_t)(*(const uint16_t*)(b + 8)) * 16;
    h = find_pat(b, n, P_SC_HEAD, sizeof P_SC_HEAD / 2, hdr, n);
    if (h < 0) h = h2 = find_pat(b, n, P_SC_HEAD2, sizeof P_SC_HEAD2 / 2, hdr, n);
    k = find_pat(b, n, P_SC_HOOK, sizeof P_SC_HOOK / 2, hdr, n);
    g = find_pat(b, n, P_GL, sizeof P_GL / 2, hdr, n);
    if (h < 0 || k < 0 || g < 0 || k < h || k - h > 0x100) { dbg("interp: pattern not found %d %d %d\n", h, k, g); return 0; }
    e = find_pat(b, n, P_GL_END, sizeof P_GL_END / 2, (uint32_t)g, (uint32_t)g + 0x200);
    tf = find_pat(b, n, P_TF, sizeof P_TF / 2, hdr, n);
    if (e < 0 || tf < 0) { dbg("interp: GetLongest end / textFonts not found %d %d\n", e, tf); return 0; }
    g_v_tfonts = *(const uint16_t*)(b + tf + 13);
    if (h2 >= 0) {
        g_v_port = *(const uint16_t*)(b + h + 14);
        g_v_y = *(const uint16_t*)(b + h + 0x21);
        g_v_x = *(const uint16_t*)(b + h + 0x31);
    } else {
        g_v_port = *(const uint16_t*)(b + h + 8);
        g_v_y = *(const uint16_t*)(b + h + 0x1c);
        g_v_x = *(const uint16_t*)(b + h + 0x2c);
    }
    g_gl_ret = (uint16_t)(e + 4 - g);
    k += 17;
    put_cb(b + k, CB_CHAR);
    b[k + 4] = 0x90; b[k + 5] = 0x90;
    put_cb(b + g, CB_LONGEST);
    dbg("interp: stdchar hook %x getlongest %x (retf +%x) port %04x x %04x y %04x\n", k, g, g_gl_ret, g_v_port, g_v_x, g_v_y);
    return 1;
}
static int find_first(const uint8_t *b, uint32_t n, const short *pat, int len, uint32_t from, uint32_t to)
{
    uint32_t k;
    int j;
    if (to > n) to = n;
    for (k = from; k + len <= to; k++) {
        for (j = 0; j < len; j++) if (pat[j] >= 0 && b[k + j] != (uint8_t)pat[j]) break;
        if (j == len) return (int)k;
    }
    return -1;
}
#include "pick.inc"

/* SCI0 の 16 ビットのインタプリタ（QG2 の SCIV.EXE を LZEXE から戻したもの）。成功で 1 */
static int patch_interp0(uint8_t *b, uint32_t n)
{
    /* StdChar の頭: push es; mov [ch],ax; mov si,[thePort]; mov dx,[si+1c]; and dx,0f */
    PAT(P_SC_HEAD[]) = {0x06,0xa3,-1,-1,0x8b,0x36,-1,-1,0x8b,0x54,0x1c,0x83,0xe2,0x0f};
    /* x = port.left + pen.x: mov bx,[si+14]; add bx,[si+8]; mov [x],bx */
    PAT(P_SC_X[]) = {0x8b,0x5c,0x14,0x03,0x5c,0x08,0x89,0x1e,-1,-1};
    /* 字の範囲を確かめた後: shl bx,1; add si,es:[bx+si+6]; mov al,es:[si] */
    PAT(P_SC_HOOK[]) = {0x26,0x3b,0x5c,0x02,0x7d,0x05,0x26,0x3b,0x1c,0x7d,0x03,0xe9,-1,-1,0xd1,0xe3,0x26,0x03,0x70,0x06,0x26,0x8a,0x04};
    /* GetLongest(char **str, int maxWidth) */
    PAT(P_GL[]) = {0x55,0x8b,0xec,0x81,0xec,0x0a,0x00,0x57,0x56,0xc7,0x46,0xf8,0x00,0x00,0xc7,0x46,0xf6,0x00,0x00,0x8b,0x5e,0x06,0x8b,0x07,0x89,0x46,0xfc,0x89,0x46,0xfa};
    PAT(P_GL_END[]) = {0x5e,0x5f,0x8b,0xe5,0x5d,0xcb};
    uint32_t hdr;
    int h, x, k, g, e;
    if (n < 0x400 || b[0] != 'M' || b[1] != 'Z' || !pick_callbacks()) return 0;
    hdr = (uint32_t)(*(const uint16_t*)(b + 8)) * 16;
    h = find_pat(b, n, P_SC_HEAD, sizeof P_SC_HEAD / 2, hdr, n);
    k = find_pat(b, n, P_SC_HOOK, sizeof P_SC_HOOK / 2, hdr, n);
    g = find_pat(b, n, P_GL, sizeof P_GL / 2, hdr, n);
    if (h < 0 || k < 0 || g < 0 || k < h || k - h > 0x100) { dbg("interp0: pattern not found %d %d %d\n", h, k, g); return 0; }
    x = find_first(b, n, P_SC_X, sizeof P_SC_X / 2, (uint32_t)h, (uint32_t)k);
    e = find_first(b, n, P_GL_END, sizeof P_GL_END / 2, (uint32_t)g, (uint32_t)g + 0x400);
    if (x < 0 || e < 0) { dbg("interp0: x / GetLongest end not found %d %d\n", x, e); return 0; }
    g_v_port = *(const uint16_t*)(b + h + 6);
    g_v_x = *(const uint16_t*)(b + x + 8);
    g_v_y = 0;
    g_v_tfonts = 0;
    g_gl_ret = (uint16_t)(e + 5 - g);
    k += 14;
    put_cb(b + k, CB_CHAR);
    b[k + 4] = 0x90; b[k + 5] = 0x90;
    put_cb(b + g, CB_LONGEST);
    {   /* send の相手がオブジェクトでない（消えたクローン）ときは止めずに、引数を捨てて結果 0 で戻る。
         * 原作 950 Feature の init がグローバル 52 に残った消えたリストへ送る。訳でヒープの並びが変わると
         * 元は別のオブジェクトが再利用していた所が空になり、PMachine のエラー 4（Oops!）で終わってしまう */
        PAT(P_SEND_ERR[]) = {0x53,0xb8,0x04,0x00,0x50,0x55,0x56,0x9a,-1,-1,-1,-1,0x83,0xc4,0x08,
                             0xff,0x36,-1,-1,0x06,0x8c,0xd8,0x8e,0xc0,0x81,0x7f,0xf6,0x34,0x12,0x75,0xe1};
        PAT(P_SEND_RET[]) = {0x07,0x5b,0x89,0x1e,-1,-1,0x8b,0x4f,0x02,0xe3,0x03,0x8e,0xc1,0xcb};
        PAT(P_ACC[]) = {0x8b,0x07,0xa3};
        int se = find_pat(b, n, P_SEND_ERR, sizeof P_SEND_ERR / 2, hdr, n), sr, ac;
        if (se >= 0) {
            sr = find_first(b, n, P_SEND_RET, sizeof P_SEND_RET / 2, (uint32_t)se, (uint32_t)se + 0x80);
            ac = find_first(b, n, P_ACC, sizeof P_ACC / 2, (uint32_t)se, (uint32_t)se + 0x100);
            if (sr > se + 10 && sr - (se + 10) < 0x80 && ac > 0) {
                uint8_t *c = b + se;
                c[0] = 0x2b; c[1] = 0xea;                                   /* sub bp, dx（引数を捨てる） */
                c[2] = 0xc7; c[3] = 0x06; c[4] = b[ac + 3]; c[5] = b[ac + 4]; c[6] = 0; c[7] = 0;   /* mov [acc], 0 */
                c[8] = 0xeb; c[9] = (uint8_t)(sr - (se + 10));              /* jmp 戻り（9a の段の語は再配置されるので触らない） */
                dbg("interp0: send to non-object -> skip (%x -> %x)\n", se, sr);
            }
        }
    }
    pk_find(b, n, hdr);
    g_sci0 = 1;
    dbg("interp0: stdchar hook %x getlongest %x (retf +%x) port %04x x %04x\n", k, g, g_gl_ret, g_v_port, g_v_x);
    return 1;
}
static const char *interp_path(const char *orig, const game_t *gm, char *buf)
{
    uint32_t n, key;
    uint8_t *b;
    const char *bn = base_name(orig);
    if (!pick_callbacks()) return NULL;
    key = g_blob_crc ^ ((uint32_t)g_cb_base * 0x9e3779b1u);
    b = read_all(orig, &n);
    if (!b) return NULL;
    wsprintfA(buf, "%s\\%s", g_dir, gm->id);
    CreateDirectoryA(buf, NULL);
    wsprintfA(buf, "%s\\%s\\%08X_%u_%s", g_dir, gm->id, key, n, bn);
    if (gm->lz) {                     /* LZEXE を戻してから差し込む */
        uint32_t un;
        uint8_t *u = unlzexe(b, n, &un);
        free(b);
        if (!u) { dbg("interp0: not LZEXE 0.91\n"); return NULL; }
        b = u; n = un;
    }
    if (IS32(gm) ? !patch_interp32(b, n) : gm->sci0 ? !patch_interp0(b, n) : !patch_interp(b, n)) { free(b); return NULL; }
    if (!file_exists(buf)) {   /* 前の版の写しを消してから書く */
        char pat[MAX_PATH], old[MAX_PATH];
        WIN32_FIND_DATAA fd;
        HANDLE fh;
        wsprintfA(pat, "%s\\%s\\????????_*_%s", g_dir, gm->id, bn);
        fh = FindFirstFileA(pat, &fd);
        if (fh != INVALID_HANDLE_VALUE) {
            do { wsprintfA(old, "%s\\%s\\%s", g_dir, gm->id, fd.cFileName); DeleteFileA(old); } while (FindNextFileA(fh, &fd));
            FindClose(fh);
        }
        if (!write_all(buf, b, n)) { free(b); return NULL; }
    }
    free(b);
    return buf;
}

static FILE *__cdecl hook_fopen(const char *name, const char *mode)
{
    char buf[MAX_PATH], dir[MAX_PATH];
    const char *bn, *pp = NULL;
    const game_t *gm;
    FILE *f;
    if (!name || !g_enabled || (mode && (strchr(mode, 'w') || strchr(mode, 'a')))) return real_fopen(name, mode);
#ifdef QF_TEST
    if (g_logon > 1) dbg("fopen %s (%s)\n", name, mode ? mode : "");
#endif
    bn = base_name(name);
    {
        int l = lstrlenA(bn);
        int is_map = !_stricmp(bn, "RESOURCE.MAP"), is_vol = !_stricmp(bn, "RESOURCE.000");
        int is_msg = l > 4 && !_stricmp(bn + l - 4, ".MSG") && isdigit((unsigned char)bn[0]);
        int is_hs = l > 4 && (!_stricmp(bn + l - 4, ".HEP") || !_stricmp(bn + l - 4, ".SCR")) && isdigit((unsigned char)bn[0]);
        int is_font = !_stricmp(bn, "FONT.000");
        int is_mv = !_stricmp(bn, "MESSAGE.MAP") || !_stricmp(bn, "RESOURCE.MSG");
        int is_exe = 0, i;
        for (i = 0; i < (int)NGAMES; i++) if (!_stricmp(bn, GAMES[i].exe)) is_exe = 1;
        if (!is_map && !is_vol && !is_msg && !is_hs && !is_exe && !is_font && !is_mv) return real_fopen(name, mode);
    }
    dir_of(name, dir);
    gm = game_of_dir(dir);
    if (!gm) return real_fopen(name, mode);
    EnterCriticalSection(&g_cs);
    if (gm->sci0) {
        if (!_stricmp(bn, gm->exe)) {
            pp = interp_path(name, gm, buf);
            if (pp && !install_callbacks()) pp = NULL;
        } else if (build_resources0(dir, gm)) {
            if (!_stricmp(bn, "RESOURCE.MAP")) pp = g_mapcopy;
            else if (!_stricmp(bn, "RESOURCE.000")) pp = g_volcopy;
            else if (!_stricmp(bn, "FONT.000") && file_exists(g_font0copy)) pp = g_font0copy;
        }
    } else if (!_stricmp(bn, "FONT.000")) {
        pp = NULL;
    } else if (IS32(gm) && (!_stricmp(bn, "RESOURCE.MAP") || !_stricmp(bn, "RESOURCE.000"))) {
        if (build_resources32(dir, gm)) pp = !_stricmp(bn, "RESOURCE.MAP") ? g_mapcopy : g_volcopy;
    } else if (IS32(gm) && _stricmp(bn, gm->exe)) {
        pp = NULL;
    } else if (!_stricmp(bn, "RESOURCE.MAP") || !_stricmp(bn, "RESOURCE.000")) {
        if (build_resources(dir, gm)) pp = !_stricmp(bn, "RESOURCE.MAP") ? g_mapcopy : g_volcopy;
    } else if (!_stricmp(bn, "MESSAGE.MAP") || !_stricmp(bn, "RESOURCE.MSG")) {
        if (gm->msgvol && build_resources(dir, gm) && g_mmapcopy[0]) pp = !_stricmp(bn, "MESSAGE.MAP") ? g_mmapcopy : g_mvolcopy;
    } else if (!_stricmp(bn, gm->exe)) {
        pp = interp_path(name, gm, buf);
        if (pp && !install_callbacks()) pp = NULL;
    } else {
        int l = lstrlenA(bn);
        build_resources(dir, gm);
        if (!_stricmp(bn + l - 4, ".MSG")) pp = msg_patch_path(name, gm, buf);
        else {   /* heap / スクリプトのパッチファイル: build_resources が写しを作っていれば、それ */
            wsprintfA(buf, "%s\\%s\\%08X_%u.%s", g_dir, gm->id, g_blob_crc, atoi(bn), bn + l - 3);
            if (file_exists(buf)) pp = buf;
        }
    }
    LeaveCriticalSection(&g_cs);
    if (pp) {
        f = real_fopen(pp, (mode && strchr(mode, '+')) ? "rb" : mode);
        if (f) { dbg("redirect %s -> %s (%s)\n", name, pp, mode); return f; }
    }
    return real_fopen(name, mode);
}
static int hook_iat(void)
{
    uint8_t *base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS*)(base + dh->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *id = (IMAGE_IMPORT_DESCRIPTOR*)(base + dd->VirtualAddress);
    int done = 0;
    for (; id->Name; id++) {
        const char *dll = (const char*)(base + id->Name);
        IMAGE_THUNK_DATA *ot, *ft;
        if (_stricmp(dll, "msvcrt.dll")) continue;
        ot = (IMAGE_THUNK_DATA*)(base + (id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk));
        ft = (IMAGE_THUNK_DATA*)(base + id->FirstThunk);
        for (; ot->u1.AddressOfData; ot++, ft++) {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD old;
            if (ot->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            ibn = (IMAGE_IMPORT_BY_NAME*)(base + ot->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, "fopen")) continue;
            VirtualProtect(&ft->u1.Function, 4, PAGE_READWRITE, &old);
            ft->u1.Function = (DWORD)(uintptr_t)hook_fopen;
            VirtualProtect(&ft->u1.Function, 4, old, &old);
            done = 1;
        }
    }
    return done;
}

#ifdef QF_TEST
#include "testdbg.inc"
#endif

static void init(HMODULE self)
{
    char la[MAX_PATH];
#ifdef QF_TEST
    char v[8];
#endif
    HMODULE crt;
    InitializeCriticalSection(&g_cs);
    if (!GetEnvironmentVariableA("LOCALAPPDATA", la, MAX_PATH)) return;
    wsprintfA(g_dir, "%s\\QFG_JP", la);
    CreateDirectoryA(g_dir, NULL);
    lstrcpyA(g_tdir, g_dir);
#ifdef QF_TEST
    {   char gm[16];   /* 作品ごとに分ける（並行して別の作品を試せるように） */
        if (GetEnvironmentVariableA("QF_GAME", gm, sizeof gm) > 0) { wsprintfA(g_tdir, "%s\\%s", g_dir, gm); CreateDirectoryA(g_tdir, NULL); }
    }
    g_logon = GetEnvironmentVariableA("QF_LOG", v, sizeof v) > 0 ? (v[0] == '2' ? 2 : 1) : 0;
    g_nohi = GetEnvironmentVariableA("QF_NOHI", v, sizeof v) > 0;
#endif
    if (!find_dosbox()) { dbg("unknown DOSBox build\n"); return; }
    crt = GetModuleHandleA("msvcrt.dll");
    if (!crt) return;
    real_fopen = (fopen_t)GetProcAddress(crt, "fopen");
    if (!real_fopen) return;
    if (!load_blob(self)) { dbg("no patch data\n"); return; }
    if (!hook_iat()) { dbg("fopen import not found\n"); return; }
#ifdef QF_TEST
    testdbg_init();
    if (GetEnvironmentVariableA("QF_NOJP", v, sizeof v) > 0) return;
#endif
    g_enabled = 1;
    hires_init();
#ifdef QF_TEST
    if (GetEnvironmentVariableA("QF_NOPICK", v, sizeof v) == 0)
#endif
    pick_init();
    dbg("QFG JP active, blob %08X, %d glyphs\n", g_blob_crc, g_ngl);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        proxy_init();
        init(h);
#ifdef QF_TEST
        testio_init();
#endif
    }
    return TRUE;
}
