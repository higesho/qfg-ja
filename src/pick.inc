/* ------------------------------------------------------------ 命令の選択窓（QG2。qfg_jp.c から #include する）
 * パーサーの作品で、英語の命令を日本語の二段の一覧（動詞 → 物）から選べるようにする。
 *  - 表はパッチデータの 'C' 節: 作品名[4], u32 件数, {u16 スクリプト, u8 鍵の長さ, u8 動詞の長さ, u8 物の長さ, u8 英語の長さ, 動詞, 物, 英語, 鍵}
 *    鍵のある行（どこでも読み込まれるスクリプト 0 の物の命令）は、鍵の語を画面で一度描くまで出さない。見た語は QG2\\seen.txt に覚える
 *    動詞・物は字の符号（make_patch.py の Codec）、英語はゲームに打つ文。並びは動詞の順（make_patch.py で並べる）
 *  - 候補は、インタプリタが今読み込んでいるスクリプト（DS:scriptList。LoadScript の AddKeyToEnd から探す）の行
 *  - F12 か右クリックで開く。そのコマを描き終えたら（GFX_EndUpdate の後）、ゲームを止めたまま窓の中で入力を待ち、
 *    前のコマの出力に窓を描き足す。文の窓や入力欄が出ている間（DS:windowList が絵の窓より長い）は開かない
 *  - 選んだ英語は、SDL のキーとして 1 字ずつ打つ（SDL_PollEvent の横取りの中で、少しずつ積む）
 *  - 字は 2 倍以上の拡大で東雲 16 ドット（hires.inc と同じ字形）、等倍で美咲 8 ドット。出力が 32 ビットのときだけ */
typedef struct { uint8_t type, which, state, pad; uint8_t scancode, p1, p2, p3; int32_t sym; int32_t mod; uint16_t unicode; uint16_t p4; } sdl_key_t;
typedef struct { uint8_t type, which, state, pad; uint16_t x, y; int16_t xrel, yrel; } sdl_motion_t;
typedef struct { uint8_t type, which, button, state; uint16_t x, y; } sdl_button_t;
typedef struct { uint32_t flags; void *format; int32_t w, h; } sdl_surf_t;
enum { SDLE_KEYDOWN = 2, SDLE_KEYUP = 3, SDLE_MOTION = 4, SDLE_BDOWN = 5, SDLE_BUP = 6, SDLE_QUIT = 12 };
enum { SK_BS = 8, SK_TAB = 9, SK_RET = 13, SK_ESC = 27, SK_KPENTER = 271, SK_UP = 273, SK_DOWN = 274, SK_RIGHT = 275,
       SK_LEFT = 276, SK_HOME = 278, SK_END = 279, SK_PGUP = 280, SK_PGDN = 281, SK_F12 = 293 };

static int (__cdecl *pk_real_poll)(void *);
static int (__cdecl *pk_push)(void *);
static sdl_surf_t *(__cdecl *pk_getsurf)(void);
static uint16_t g_pk_scrlist, g_pk_winlist;   /* DS の中: scriptList, windowList */
static int g_pk_ok;                          /* 表と番地がそろった */

typedef struct { uint16_t scr; const uint8_t *v, *o, *e, *k; uint8_t vl, ol, el, kl; } pkrow_t;
static pkrow_t *g_pkr;
static const uint8_t *g_pk_lbl_only;         /* 物のない行の名前（「（そのまま）」） */
static int g_pk_lbl_only_n;

/* ---- 見た語（鍵） ---- */
#define PK_MAXK 64
static const uint8_t *g_pk_key[PK_MAXK];
static uint8_t g_pk_keyl[PK_MAXK], g_pk_seen[PK_MAXK];
static int g_pk_nkey;
static uint8_t g_pk_txt[64];
static int g_pk_ntxt;
static char g_pk_seenpath[MAX_PATH];
static int pk_key_of(const pkrow_t *r)
{
    int i;
    if (!r->kl) return -1;
    for (i = 0; i < g_pk_nkey; i++) if (g_pk_keyl[i] == r->kl && !memcmp(g_pk_key[i], r->k, r->kl)) return i;
    return -2;
}
static void pk_seen_save(void)
{
    FILE *f = fopen(g_pk_seenpath, "w");
    int i, j;
    if (!f) return;
    for (i = 0; i < g_pk_nkey; i++) {
        if (!g_pk_seen[i]) continue;
        for (j = 0; j < g_pk_keyl[i]; j++) fprintf(f, "%02x", g_pk_key[i][j]);
        fprintf(f, "\n");
    }
    fclose(f);
}
static void pk_seen_load(void)
{
    FILE *f;
    char line[256];
    int i, j;
    wsprintfA(g_pk_seenpath, "%s\\QG2", g_dir);
    CreateDirectoryA(g_pk_seenpath, NULL);
    wsprintfA(g_pk_seenpath, "%s\\QG2\\seen.txt", g_dir);
    if ((f = fopen(g_pk_seenpath, "r")) == NULL) return;
    while (fgets(line, sizeof line, f)) {
        uint8_t b[120];
        int n = 0;
        unsigned v;
        for (j = 0; line[j * 2] && line[j * 2 + 1] && n < 120 && sscanf(line + j * 2, "%2x", &v) == 1; j++) b[n++] = (uint8_t)v;
        for (i = 0; i < g_pk_nkey; i++) if (g_pk_keyl[i] == n && !memcmp(g_pk_key[i], b, n)) g_pk_seen[i] = 1;
    }
    fclose(f);
}
/* cb_char から: 描いた字（1 バイトずつ）。2 バイトの字の後ろの方で、鍵がちょうど終わったかを見る */
static void pk_drawn(uint8_t c)
{
    int i, hit = 0;
    if (!g_pk_nkey) return;
    if (g_pk_ntxt == (int)sizeof g_pk_txt) { memmove(g_pk_txt, g_pk_txt + 1, sizeof g_pk_txt - 1); g_pk_ntxt--; }
    g_pk_txt[g_pk_ntxt++] = c;
    if (!IS_TRAIL(c)) return;
    for (i = 0; i < g_pk_nkey; i++) {
        int l = g_pk_keyl[i];
        if (g_pk_seen[i] || l > g_pk_ntxt || memcmp(g_pk_txt + g_pk_ntxt - l, g_pk_key[i], l)) continue;
        g_pk_seen[i] = 1; hit = 1;
    }
    if (hit) pk_seen_save();
}

static int g_npkr;

static int pk_key_of(const pkrow_t *r);
static void pk_seen_load(void);
static void pk_load(const char *game)
{
    const uint8_t *p = g_blob + 8, *end = g_blob + g_blob_len;
    uint32_t ns = *(const uint32_t*)(g_blob + 4), i;
    for (i = 0; i < ns && p + 5 <= end; i++) {
        uint32_t len = *(const uint32_t*)(p + 1);
        const uint8_t *d = p + 5;
        if (p[0] == 'C' && !memcmp(d, game, strlen(game))) {
            uint32_t n = *(const uint32_t*)(d + 4), k;
            const uint8_t *q = d + 8;
            g_pkr = (pkrow_t*)calloc(n + 1, sizeof(pkrow_t));
            for (k = 0; k < n && q + 6 <= d + len; k++) {
                pkrow_t *r = &g_pkr[k];
                r->scr = *(const uint16_t*)q;
                r->kl = q[2]; r->vl = q[3]; r->ol = q[4]; r->el = q[5];
                r->v = q + 6; r->o = r->v + r->vl; r->e = r->o + r->ol; r->k = r->e + r->el;
                q = r->k + r->kl;
                if (r->scr == 0xffff) { g_pk_lbl_only = r->v; g_pk_lbl_only_n = r->vl; k--; }   /* 物のない行の名前 */
            }
            g_npkr = (int)k;
            for (k = 0; k < (uint32_t)g_npkr; k++)
                if (pk_key_of(&g_pkr[k]) == -2 && g_pk_nkey < PK_MAXK) { g_pk_key[g_pk_nkey] = g_pkr[k].k; g_pk_keyl[g_pk_nkey++] = g_pkr[k].kl; }
            pk_seen_load();
        }
        p = d + len;
    }
}

/* ---- 打鍵を積む ---- */
static char g_pk_q[160];
static int g_pk_qn, g_pk_qp;
static DWORD g_pk_qt;
static int pk_scan(char c)
{
    static const char *row[4] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
    static const int sc0[4] = {0x02, 0x10, 0x1e, 0x2c};
    int r;
    if (c == ' ') return 0x39;
    if (c == '\r') return 0x1c;
    if (c == '-') return 0x0c;
    if (c == '\'') return 0x28;
    if (c == ',') return 0x33;
    if (c == '.') return 0x34;
    for (r = 0; r < 4; r++) { const char *q = strchr(row[r], c); if (q) return sc0[r] + (int)(q - row[r]); }
    return 0;
}
static void pk_key(int sym, int down)
{
    sdl_key_t e;
    memset(&e, 0, sizeof e);
    e.type = (uint8_t)(down ? SDLE_KEYDOWN : SDLE_KEYUP);
    e.state = (uint8_t)(down ? 1 : 0);
    e.scancode = (uint8_t)pk_scan((char)sym);
    e.sym = sym == '\r' ? SK_RET : sym;
    e.unicode = (uint16_t)(down ? sym : 0);
    pk_push(&e);
}
static void pk_feed(void)
{
    DWORD t = GetTickCount();
    if (g_pk_qp >= g_pk_qn || t - g_pk_qt < 30) return;
    g_pk_qt = t;
    pk_key((uint8_t)g_pk_q[g_pk_qp], 1);
    pk_key((uint8_t)g_pk_q[g_pk_qp], 0);
    g_pk_qp++;
}
static void pk_type(const uint8_t *e, int n)
{
    int i, k = 0;
    for (i = 0; i < n && k < (int)sizeof g_pk_q - 2; i++) {
        char c = (char)e[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (pk_scan(c)) g_pk_q[k++] = c;
    }
    g_pk_q[k++] = '\r';
    g_pk_qn = k; g_pk_qp = 0; g_pk_qt = 0;
}

/* ---- インタプリタの状態 ---- */
static uint8_t g_pk_loaded[1024 / 8];
static int pk_read_scripts(void)
{
    uint32_t ds = g_pk_ds;
    uint16_t n;
    int k = 0;
    memset(g_pk_loaded, 0, sizeof g_pk_loaded);
    if (!ds) return 0;
    n = rw(ds + g_pk_scrlist);
    while (n && k < 200) {
        uint16_t s = rw(ds + (uint16_t)(n + 4));
        if (s < 1024) g_pk_loaded[s >> 3] |= (uint8_t)(1 << (s & 7));
        n = rw(ds + n); k++;
    }
    return k;
}
static int pk_windows(void)
{
    uint32_t ds = g_pk_ds;
    uint16_t n;
    int k = 0;
    if (!ds) return 99;
    n = rw(ds + g_pk_winlist);
    while (n && k < 50) { n = rw(ds + n); k++; }
    return k;
}

/* ---- 一覧 ---- */
#define PK_MAXV 64
#define PK_MAXO 400
#define PK_ROWS 15
static int g_pk_act[2048], g_pk_nact;
static int g_pk_v[PK_MAXV], g_pk_nv;         /* 動詞: 最初の行の番号 */
static int g_pk_o[PK_MAXO], g_pk_no;         /* 物: 行の番号 */
static int g_pk_stage, g_pk_sel[2], g_pk_top[2];
static int same(const uint8_t *a, int an, const uint8_t *b, int bn) { return an == bn && !memcmp(a, b, an); }
static int pk_collect(void)
{
    int i, j, room = 0;
    g_pk_nact = 0; g_pk_nv = 0;
    pk_read_scripts();
    for (i = 0; i < g_npkr; i++) {
        pkrow_t *r = &g_pkr[i];
        if (r->scr >= 1024 || !(g_pk_loaded[r->scr >> 3] & (1 << (r->scr & 7)))) continue;
        if (r->kl) { int kk = pk_key_of(r); if (kk < 0 || !g_pk_seen[kk]) continue; }
        for (j = 0; j < g_pk_nact; j++) {
            pkrow_t *q = &g_pkr[g_pk_act[j]];
            if (same(q->v, q->vl, r->v, r->vl) && same(q->o, q->ol, r->o, r->ol)) break;
        }
        if (j < g_pk_nact) continue;
        if (g_pk_nact < 2048) g_pk_act[g_pk_nact++] = i;
        if (r->scr >= 30) room++;
        for (j = 0; j < g_pk_nv; j++) { pkrow_t *q = &g_pkr[g_pk_v[j]]; if (same(q->v, q->vl, r->v, r->vl)) break; }
        if (j == g_pk_nv && g_pk_nv < PK_MAXV) g_pk_v[g_pk_nv++] = i;
    }
    return room;
}
static void pk_objects(void)
{
    pkrow_t *v = &g_pkr[g_pk_v[g_pk_sel[0]]];
    int i;
    g_pk_no = 0;
    for (i = 0; i < g_pk_nact && g_pk_no < PK_MAXO; i++) {
        pkrow_t *r = &g_pkr[g_pk_act[i]];
        if (same(r->v, r->vl, v->v, v->vl)) g_pk_o[g_pk_no++] = g_pk_act[i];
    }
}

/* ---- 描く（ゲームの座標 320x200 で考え、出力では S 倍） ---- */
static uint32_t *g_pk_o32;
static uint32_t g_pk_p4;
static int g_pk_S;
static void pk_fill(int x0, int y0, int x1, int y1, uint8_t col)
{
    uint32_t c = ((const uint32_t*)(uintptr_t)A_LUT)[col];
    int x, y, S = g_pk_S;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SW) x1 = SW;
    if (y1 > SH) y1 = SH;
    for (y = y0 * S; y < y1 * S; y++)
        for (x = x0 * S; x < x1 * S; x++) g_pk_o32[y * g_pk_p4 + x] = c;
}
/* 1 字。戻り値は字の幅（ゲームの点） */
static int pk_glyph(int x, int y, int g, uint8_t col)
{
    uint32_t c = ((const uint32_t*)(uintptr_t)A_LUT)[col];
    int half = (g_gl[g].kin & HALF_KIN) != 0, S = g_pk_S, w = half ? ASCW : JPW, R, X, a, b;
    if (x + w > SW) return w;
    if (S >= 2) {
        int K = S / 2, gw = half ? 8 : 16;
        int ox = x * S + (w * S - gw * K) / 2, oy = y * S + (10 * S - 16 * K) / 2;
        for (R = 0; R < 16; R++) {
            uint16_t bits = g_gl[g].s[R];
            for (X = 0; X < gw; X++) {
                if (!(bits & (0x8000 >> X))) continue;
                for (b = 0; b < K; b++) for (a = 0; a < K; a++) {
                    int xx = ox + X * K + a, yy = oy + R * K + b;
                    if (xx >= 0 && xx < SW * S && yy >= 0 && yy < SH * S) g_pk_o32[yy * g_pk_p4 + xx] = c;
                }
            }
        }
    } else {
        for (R = 0; R < 8; R++) for (X = 0; X < w; X++)
            if (g_gl[g].m[R] & (0x80 >> X)) g_pk_o32[(y + 1 + R) * g_pk_p4 + x + X] = c;
    }
    return w;
}
static int pk_text(int x, int y, const uint8_t *s, int n, uint8_t col, int maxw)
{
    int i = 0, x0 = x;
    while (i < n) {
        uint8_t c = s[i];
        int g = -1;
        if (IS_LEAD(c) && i + 1 < n) { g = glyph_of(c, s[i + 1]); i += 2; }
        else { if (g_code2g[c]) g = g_code2g[c] - 1; i++; }
        if (g < 0) { x += ASCW; continue; }
        if (x - x0 + ((g_gl[g].kin & HALF_KIN) ? ASCW : JPW) > maxw) break;
        x += pk_glyph(x, y, g, col);
    }
    return x - x0;
}
static int pk_width(const uint8_t *s, int n)
{
    int i = 0, w = 0;
    while (i < n) {
        uint8_t c = s[i];
        int g = -1;
        if (IS_LEAD(c) && i + 1 < n) { g = glyph_of(c, s[i + 1]); i += 2; }
        else { if (g_code2g[c]) g = g_code2g[c] - 1; i++; }
        w += g >= 0 && !(g_gl[g].kin & HALF_KIN) ? JPW : ASCW;
    }
    return w;
}
static int g_pk_bx[2], g_pk_by[2], g_pk_bw[2], g_pk_rows[2];
static void pk_label(int st, int k, const uint8_t **s, int *n)
{
    pkrow_t *r = &g_pkr[st == 0 ? g_pk_v[k] : g_pk_o[k]];
    if (st == 0) { *s = r->v; *n = r->vl; }
    else if (r->ol) { *s = r->o; *n = r->ol; }
    else { *s = g_pk_lbl_only; *n = g_pk_lbl_only_n; }
}
static void pk_layout(void)
{
    int st, k, n;
    for (st = 0; st < 2; st++) {
        int cnt = st == 0 ? g_pk_nv : g_pk_no, w = 40;
        for (k = 0; k < cnt; k++) { const uint8_t *s; int l; pk_label(st, k, &s, &l); n = pk_width(s, l); if (n > w) w = n; }
        g_pk_rows[st] = cnt < PK_ROWS ? cnt : PK_ROWS;
        g_pk_bw[st] = w + 12;
        g_pk_by[st] = 20;
    }
    g_pk_bx[0] = 6;
    g_pk_bx[1] = g_pk_bx[0] + g_pk_bw[0] + 4;
    if (g_pk_bx[1] + g_pk_bw[1] > SW - 4) g_pk_bx[1] = SW - 4 - g_pk_bw[1];
    if (g_pk_bx[1] < 40) g_pk_bx[1] = 40;
    if (g_pk_bx[1] + g_pk_bw[1] > SW - 2) g_pk_bw[1] = SW - 2 - g_pk_bx[1];
}
static void pk_box(int st)
{
    int x = g_pk_bx[st], y = g_pk_by[st], w = g_pk_bw[st], rows = g_pk_rows[st], cnt = st == 0 ? g_pk_nv : g_pk_no, k;
    int h = rows * 10 + 8;
    pk_fill(x - 1, y - 1, x + w + 1, y + h + 1, 0);
    pk_fill(x, y, x + w, y + h, 15);
    pk_fill(x + 1, y + 1, x + w - 1, y + h - 1, 0);
    pk_fill(x + 2, y + 2, x + w - 2, y + h - 2, 15);
    for (k = 0; k < rows && g_pk_top[st] + k < cnt; k++) {
        int i = g_pk_top[st] + k, yy = y + 4 + k * 10, on = i == g_pk_sel[st];
        const uint8_t *s; int l;
        pk_label(st, i, &s, &l);
        if (on) pk_fill(x + 3, yy, x + w - 3, yy + 10, (uint8_t)(st == g_pk_stage ? 1 : 8));
        pk_text(x + 6, yy, s, l, (uint8_t)(on ? 15 : 0), w - 9);
    }
    if (g_pk_top[st] > 0) pk_fill(x + w / 2 - 6, y - 1, x + w / 2 + 6, y + 1, 1);                    /* 上にまだある */
    if (g_pk_top[st] + rows < cnt) pk_fill(x + w / 2 - 6, y + h - 1, x + w / 2 + 6, y + h + 1, 1);  /* 下にまだある */
}
static int pk_draw(void)
{
    uint8_t *pix;
    uint32_t pitch, r;
    uint16_t ch[3];
    int S = (int)*(const uint32_t*)(uintptr_t)A_SIZE;
    r = real_gstart(&pix, &pitch);
    if (!(r & 0xff)) return 0;
    if (S < 1 || S > 4 || *(const uint32_t*)(uintptr_t)A_OUTMODE != 3 || pitch < (uint32_t)(SW * S * 4)) {
        ch[0] = 0; ch[1] = 0; ch[2] = 0;
        real_gend(ch);
        return 0;
    }
    g_pk_o32 = (uint32_t*)pix; g_pk_p4 = pitch / 4; g_pk_S = S;
    pk_box(0);
    if (g_pk_stage == 1) pk_box(1);
#ifdef QF_TEST
    {   /* 試験: dump.req があれば窓を描いた画面を out.bin に（overlay は画面撮影で写らないため） */
        char rq[MAX_PATH], ob[MAX_PATH];
        FILE *f;
        wsprintfA(rq, "%s\\dump.req", g_tdir);
        if (GetFileAttributesA(rq) != INVALID_FILE_ATTRIBUTES) {
            wsprintfA(ob, "%s\\out.bin", g_tdir);
            if ((f = fopen(ob, "wb")) != NULL) {
                int yy, wh[2];
                wh[0] = SW * S; wh[1] = SH * S;
                fwrite(wh, 4, 2, f);
                for (yy = 0; yy < wh[1]; yy++) fwrite(pix + yy * pitch, 4, wh[0], f);
                fclose(f);
            }
            DeleteFileA(rq);
        }
    }
#endif
    ch[0] = 0; ch[1] = (uint16_t)(SH * S); ch[2] = 0;
    real_gend(ch);
    return 1;
}
static void pk_clamp(int st)
{
    int cnt = st == 0 ? g_pk_nv : g_pk_no;
    if (g_pk_sel[st] >= cnt) g_pk_sel[st] = cnt - 1;
    if (g_pk_sel[st] < 0) g_pk_sel[st] = 0;
    if (g_pk_sel[st] < g_pk_top[st]) g_pk_top[st] = g_pk_sel[st];
    if (g_pk_sel[st] >= g_pk_top[st] + g_pk_rows[st]) g_pk_top[st] = g_pk_sel[st] - g_pk_rows[st] + 1;
}
/* 窓の座標（SDL の画面）→ ゲームの座標。DOSBox と同じく、縦横比を保って真ん中に置いた絵として割り戻す */
static void pk_mouse(int mx, int my, int *gx, int *gy)
{
    sdl_surf_t *s = pk_getsurf ? pk_getsurf() : NULL;
    double W = s ? s->w : SW * g_pk_S, H = s ? s->h : SH * g_pk_S, w0 = SW * g_pk_S, h0 = SH * g_pk_S, rw_ = W / w0, rh = H / h0, cw, chh, cx, cy;
    if (rw_ < rh) { cw = W; chh = h0 * rw_; } else { chh = H; cw = w0 * rh; }
    cx = (W - cw) / 2; cy = (H - chh) / 2;
    *gx = (int)((mx - cx) * SW / cw);
    *gy = (int)((my - cy) * SH / chh);
}
static int pk_hit(int st, int gx, int gy)
{
    int x = g_pk_bx[st], y = g_pk_by[st] + 4, r;
    if (gx < x || gx >= x + g_pk_bw[st] || gy < y) return -1;
    r = (gy - y) / 10;
    if (r >= g_pk_rows[st] || g_pk_top[st] + r >= (st == 0 ? g_pk_nv : g_pk_no)) return -1;
    return g_pk_top[st] + r;
}
/* 決める。1 なら打って閉じる */
static int pk_choose(void)
{
    if (g_pk_stage == 0) {
        pk_objects();
        if (g_pk_no == 1 && !g_pkr[g_pk_o[0]].ol) { pk_type(g_pkr[g_pk_o[0]].e, g_pkr[g_pk_o[0]].el); return 1; }
        g_pk_stage = 1; g_pk_sel[1] = 0; g_pk_top[1] = 0;
        pk_layout();
        return 0;
    }
    { pkrow_t *r = &g_pkr[g_pk_o[g_pk_sel[1]]]; pk_type(r->e, r->el); }
    return 1;
}
static void pk_modal(void)
{
    uint8_t e[64];
    int done = 0;
    g_pk_want = 0;
    if (pk_windows() > 2 || pk_collect() == 0 || !g_pk_nv) return;
    g_pk_stage = 0;
    if (g_pk_sel[0] >= g_pk_nv) g_pk_sel[0] = 0;
    g_pk_no = 0;
    pk_layout();
    pk_clamp(0);
    if (!pk_draw()) return;
    while (!done) {
        int redraw = 0;
        while (!done && pk_real_poll(e)) {
            int st = g_pk_stage;
            if (e[0] == SDLE_QUIT) { pk_push(e); done = 1; break; }
            if (e[0] == SDLE_KEYDOWN) {
                int sym = ((sdl_key_t*)e)->sym, rows = g_pk_rows[st];
                redraw = 1;
                if (sym == SK_UP) g_pk_sel[st]--;
                else if (sym == SK_DOWN) g_pk_sel[st]++;
                else if (sym == SK_PGUP) g_pk_sel[st] -= rows;
                else if (sym == SK_PGDN) g_pk_sel[st] += rows;
                else if (sym == SK_HOME) g_pk_sel[st] = 0;
                else if (sym == SK_END) g_pk_sel[st] = 9999;
                else if (sym == SK_RET || sym == SK_KPENTER || sym == SK_RIGHT || sym == ' ') done = pk_choose();
                else if (sym == SK_ESC || sym == SK_LEFT || sym == SK_BS || sym == SK_F12) { if (st == 1) g_pk_stage = 0; else done = 1; }
                pk_clamp(g_pk_stage);
            } else if (e[0] == SDLE_MOTION || e[0] == SDLE_BDOWN) {
                int gx, gy, h, s2;
                sdl_motion_t *m = (sdl_motion_t*)e;
                sdl_button_t *b = (sdl_button_t*)e;
                pk_mouse(e[0] == SDLE_MOTION ? m->x : b->x, e[0] == SDLE_MOTION ? m->y : b->y, &gx, &gy);
                if (e[0] == SDLE_BDOWN) dbg("pick: button %d at %d,%d -> %d,%d stage %d\n", b->button, b->x, b->y, gx, gy, st);
                if (e[0] == SDLE_BDOWN && (b->button == 4 || b->button == 5)) {           /* ホイール */
                    g_pk_sel[st] += b->button == 4 ? -1 : 1; pk_clamp(st); redraw = 1; continue;
                }
                if (e[0] == SDLE_BDOWN && b->button == 3) { if (st == 1) g_pk_stage = 0; else done = 1; redraw = 1; continue; }
                s2 = st == 1 && (h = pk_hit(1, gx, gy)) >= 0 ? 1 : (h = pk_hit(0, gx, gy)) >= 0 ? 0 : -1;
                if (s2 < 0) { if (e[0] == SDLE_BDOWN && b->button == 1 && st == 0) done = 1; continue; }
                if (s2 == 0 && st == 1 && e[0] == SDLE_MOTION) continue;                    /* 二段目を開いている間は、一段目は押したときだけ */
                if (g_pk_sel[s2] != h || g_pk_stage != s2) redraw = 1;
                g_pk_sel[s2] = h;
                if (e[0] == SDLE_BDOWN && b->button == 1) { g_pk_stage = s2; done = pk_choose(); redraw = 1; }
            }
        }
        if (redraw && !done) pk_draw();
        Sleep(15);
    }
}
static int __cdecl pk_poll(void *ev)
{
    int r;
    if (g_pk_qp < g_pk_qn) pk_feed();
    r = pk_real_poll(ev);
    if (r && g_pk_ok && g_pk_qp >= g_pk_qn) {
        uint8_t t = *(uint8_t*)ev;
        if ((t == SDLE_KEYDOWN && ((sdl_key_t*)ev)->sym == SK_F12) || (t == SDLE_BDOWN && ((sdl_button_t*)ev)->button == 3)) {
            g_pk_want = 1;
            return pk_real_poll(ev);
        }
        if (t == SDLE_BUP && ((sdl_button_t*)ev)->button == 3) return pk_real_poll(ev);
    }
    return r;
}
/* SCIV.EXE（LZEXE を戻したもの）から scriptList と windowList の位置を探す。patch_interp0 から呼ぶ */
static void pk_find(const uint8_t *b, uint32_t n, uint32_t hdr)
{
    /* LoadScript: push [bp+6]; push [bp-2]; mov ax,scriptList; push ax; call AddKeyToEnd; add sp,6; push [bp+6]; mov ax,82h; push ax */
    PAT(P_SCRL[]) = {0xff,0x76,0x06,0xff,0x76,0xfe,0xb8,-1,-1,0x50,0x9a,-1,-1,-1,-1,0x83,0xc4,0x06,0xff,0x76,0x06,0xb8,0x82,0x00,0x50};
    /* 窓の後始末: sub ax,ax; mov [list+2],ax; mov [list],ax; push [list-2]; mov ax,list; push ax; call */
    PAT(P_WINL[]) = {0x2b,0xc0,0xa3,-1,-1,0xa3,-1,-1,0xff,0x36,-1,-1,0xb8,-1,-1,0x50,0x9a};
    int a = find_pat(b, n, P_SCRL, sizeof P_SCRL / 2, hdr, n), w = find_pat(b, n, P_WINL, sizeof P_WINL / 2, hdr, n);
    if (a < 0 || w < 0 || *(const uint16_t*)(b + w + 6) != *(const uint16_t*)(b + w + 13)) { dbg("pick: lists not found %d %d\n", a, w); return; }
    g_pk_scrlist = *(const uint16_t*)(b + a + 7);
    g_pk_winlist = *(const uint16_t*)(b + w + 13);
    pk_load("QG2");
    g_pk_ok = g_npkr > 0 && pk_real_poll && pk_push;
    dbg("pick: scriptList %04x windowList %04x rows %d ok %d\n", g_pk_scrlist, g_pk_winlist, g_npkr, g_pk_ok);
}
static void pick_init(void)
{
    uint8_t *base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *id = (IMAGE_IMPORT_DESCRIPTOR*)(base + nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    HMODULE sdl = GetModuleHandleA("SDL.dll");
    if (!sdl) return;
    pk_push = (int (__cdecl*)(void*))GetProcAddress(sdl, "SDL_PushEvent");
    pk_getsurf = (sdl_surf_t *(__cdecl*)(void))GetProcAddress(sdl, "SDL_GetVideoSurface");
    for (; id->Name; id++) {
        IMAGE_THUNK_DATA *ot, *ft;
        if (_stricmp((const char*)(base + id->Name), "SDL.dll")) continue;
        ot = (IMAGE_THUNK_DATA*)(base + (id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk));
        ft = (IMAGE_THUNK_DATA*)(base + id->FirstThunk);
        for (; ot->u1.AddressOfData; ot++, ft++) {
            DWORD old;
            if (ot->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            if (strcmp((const char*)((IMAGE_IMPORT_BY_NAME*)(base + ot->u1.AddressOfData))->Name, "SDL_PollEvent")) continue;
            pk_real_poll = (int (__cdecl*)(void*))ft->u1.Function;
            VirtualProtect(&ft->u1.Function, 4, PAGE_READWRITE, &old);
            ft->u1.Function = (DWORD)(uintptr_t)pk_poll;
            VirtualProtect(&ft->u1.Function, 4, old, &old);
        }
    }
}
