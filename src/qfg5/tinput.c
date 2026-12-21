/* テスト版だけ: DirectInput を包んで、裏から入力を差し込む
 *  QG5_JP\cmd.txt に命令を書くと実行して消す（1 行 1 命令）
 *    key <DIK番号> [押す ms]   キーを押して離す
 *    down <DIK> / up <DIK>
 *    move <dx> <dy>             マウスを相対で動かす
 *    click [ms] / rclick [ms]   マウスのボタン
 *    wait <ms>
 *  協調レベルは常に「背景・非排他」にする（前面に出さずに動かすため）
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <objbase.h>

const char *qjp_dir(void);
void qlog(const char *fmt, ...);

static volatile uint8_t g_keys[256];
static volatile LONG g_mdx, g_mdy;
static volatile uint8_t g_mbtn[4];

/* オブジェクト → 種類（1 キーボード 2 マウス） */
static struct { void *obj; int kind; } g_objs[16]; static int g_nobj;
static int kind_of(void *o) { int i; for (i = 0; i < g_nobj; i++) if (g_objs[i].obj == o) return g_objs[i].kind; return 0; }
static void set_kind(void *o, int k)
{
    int i;
    for (i = 0; i < g_nobj; i++) if (g_objs[i].obj == o) { g_objs[i].kind = k; return; }
    if (g_nobj < 16) { g_objs[g_nobj].obj = o; g_objs[g_nobj++].kind = k; }
}

typedef HRESULT (WINAPI *State_t)(void *, DWORD, void *);
typedef HRESULT (WINAPI *Data_t)(void *, DWORD, void *, DWORD *, DWORD);
typedef HRESULT (WINAPI *Fmt_t)(void *, const void *);
typedef HRESULT (WINAPI *Coop_t)(void *, HWND, DWORD);
typedef HRESULT (WINAPI *Create_t)(void *, const GUID *, void **, void *);
typedef HRESULT (WINAPI *DICreate_t)(HINSTANCE, DWORD, void **, void *);
static State_t o_state; static Data_t o_data; static Fmt_t o_fmt; static Coop_t o_coop; static Create_t o_create;
static DICreate_t o_dicreate;
static int g_nstate, g_ndata;

static HRESULT WINAPI my_state(void *self, DWORD cb, void *p)
{
    HRESULT r = o_state(self, cb, p); int k = kind_of(self), i;
    if (g_nstate++ < 3) qlog("di state %p cb %lu kind %d r %lx", self, cb, k, r);
    if (r < 0) { memset(p, 0, cb); r = 0; }
    if (k == 1 && cb >= 256) {
        for (i = 0; i < 256; i++) if (g_keys[i]) ((uint8_t *)p)[i] = 0x80;
    } else if (k == 2 && cb >= 16) {
        LONG *m = (LONG *)p;
        m[0] += InterlockedExchange(&g_mdx, 0);
        m[1] += InterlockedExchange(&g_mdy, 0);
        for (i = 0; i < 4 && 12 + i < (int)cb; i++) if (g_mbtn[i]) ((uint8_t *)p)[12 + i] = 0x80;
    }
    return r;
}
static HRESULT WINAPI my_data(void *self, DWORD cb, void *p, DWORD *n, DWORD fl)
{
    HRESULT r = o_data(self, cb, p, n, fl);
    if (g_ndata++ < 3) qlog("di data %p kind %d n %lu r %lx", self, kind_of(self), n ? *n : 0, r);
    if (r < 0 && n) { *n = 0; r = 0; }
    return r;
}
static HRESULT WINAPI my_fmt(void *self, const void *fmt)
{
    DWORD size = ((const DWORD *)fmt)[3];   /* DIDATAFORMAT.dwDataSize */
    set_kind(self, size == 256 ? 1 : (size == 16 || size == 20) ? 2 : 0);
    qlog("di fmt %p size %lu", self, size);
    return o_fmt(self, fmt);
}
static HRESULT WINAPI my_coop(void *self, HWND w, DWORD fl)
{
    qlog("di coop %p flags %lx -> background", self, fl);
    return o_coop(self, w, 0x8 | 0x2);
}
static void vpatch(void **slot, void *fn, void **orig)
{
    DWORD old;
    if (*slot == fn) return;
    if (orig && !*orig) *orig = *slot;
    VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old);
    *slot = fn;
    VirtualProtect(slot, 4, old, &old);
}
static HRESULT WINAPI my_create(void *self, const GUID *g, void **dev, void *outer)
{
    HRESULT r = o_create(self, g, dev, outer);
    if (r >= 0 && dev && *dev) {
        void **vt = *(void ***)*dev;
        vpatch(&vt[9], my_state, (void **)&o_state);
        vpatch(&vt[10], my_data, (void **)&o_data);
        vpatch(&vt[11], my_fmt, (void **)&o_fmt);
        vpatch(&vt[13], my_coop, (void **)&o_coop);
        qlog("di device %p", *dev);
    }
    return r;
}
static HRESULT WINAPI my_dicreate(HINSTANCE h, DWORD ver, void **di, void *outer)
{
    HRESULT r = o_dicreate(h, ver, di, outer);
    qlog("DirectInputCreate ver %lx r %lx", ver, r);
    if (r >= 0 && di && *di) vpatch(&(*(void ***)*di)[3], my_create, (void **)&o_create);
    return r;
}
static FARPROC WINAPI my_gpa(HMODULE m, LPCSTR name)
{
    FARPROC f = GetProcAddress(m, name);
    if ((uintptr_t)name > 0xFFFF && !strcmp(name, "DirectInputCreateA") && f) {
        o_dicreate = (DICreate_t)f;
        return (FARPROC)my_dicreate;
    }
    return f;
}

static volatile uint8_t g_vk[256];
static int g_ngaks;
static SHORT WINAPI my_gaks(int vk)
{
    SHORT r = GetAsyncKeyState(vk);
    if (g_ngaks++ < 20) qlog("GetAsyncKeyState %d", vk);
    if ((vk == 1 && g_mbtn[0]) || (vk == 2 && g_mbtn[1]) || g_vk[vk & 255]) return (SHORT)0x8001;
    return r & 0x7FFF ? 0 : 0;   /* 実際のキーボード・マウスは無視する（ユーザーの操作が入らないように） */
}
typedef HRESULT (WINAPI *CoCI_t)(const GUID *, void *, DWORD, const GUID *, void **);
static HRESULT WINAPI my_coci(const GUID *cls, void *outer, DWORD ctx, const GUID *iid, void **pp)
{
    HRESULT r = CoCreateInstance((REFCLSID)cls, (LPUNKNOWN)outer, ctx, (REFIID)iid, pp);
    qlog("CoCreateInstance %08lx r %lx", cls->Data1, r);
    if (r >= 0 && pp && *pp && cls->Data1 == 0x25E609E0) vpatch(&(*(void ***)*pp)[3], my_create, (void **)&o_create);
    return r;
}

/* ---- 命令 ---- */
static DWORD WINAPI cmd_thread(LPVOID p)
{
    char path[MAX_PATH], tmp[MAX_PATH];
    sprintf(path, "%scmd.txt", qjp_dir());
    sprintf(tmp, "%scmd.run", qjp_dir());
    for (;;) {
        FILE *f; char line[256];
        Sleep(50);
        if (!MoveFileExA(path, tmp, MOVEFILE_REPLACE_EXISTING)) continue;
        f = fopen(tmp, "r");
        if (!f) continue;
        while (fgets(line, sizeof line, f)) {
            int a = 0, b = 0; char c[32] = "";
            if (sscanf(line, "%31s %d %d", c, &a, &b) < 1) continue;
            qlog("cmd %s %d %d", c, a, b);
            if (!strcmp(c, "key")) { g_keys[a & 255] = 1; Sleep(b ? b : 120); g_keys[a & 255] = 0; Sleep(80); }
            else if (!strcmp(c, "down")) g_keys[a & 255] = 1;
            else if (!strcmp(c, "up")) g_keys[a & 255] = 0;
            else if (!strcmp(c, "move")) { InterlockedExchangeAdd(&g_mdx, a); InterlockedExchangeAdd(&g_mdy, b); Sleep(60); }
            else if (!strcmp(c, "click")) { g_mbtn[0] = 1; Sleep(a ? a : 120); g_mbtn[0] = 0; Sleep(80); }
            else if (!strcmp(c, "rclick")) { g_mbtn[1] = 1; Sleep(a ? a : 120); g_mbtn[1] = 0; Sleep(80); }
            else if (!strcmp(c, "wait")) Sleep(a);
            else if (!strcmp(c, "vk")) { g_vk[a & 255] = 1; Sleep(b ? b : 120); g_vk[a & 255] = 0; Sleep(80); }
        }
        fclose(f);
        DeleteFileA(tmp);
    }
    return 0;
}

/* exe の IAT の GetProcAddress を差し替える */
static void iat_hook(const char *dll, const char *fn, void *my)
{
    HMODULE exe = GetModuleHandleA(0);
    IMAGE_NT_HEADERS *h = (IMAGE_NT_HEADERS *)((char *)exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)((char *)exe + h->OptionalHeader.DataDirectory[1].VirtualAddress);
    for (; d->Name; d++) {
        IMAGE_THUNK_DATA32 *o, *f;
        if (_stricmp((char *)exe + d->Name, dll)) continue;
        o = (IMAGE_THUNK_DATA32 *)((char *)exe + d->OriginalFirstThunk);
        f = (IMAGE_THUNK_DATA32 *)((char *)exe + d->FirstThunk);
        for (; o->u1.AddressOfData; o++, f++) {
            if (IMAGE_SNAP_BY_ORDINAL32(o->u1.Ordinal)) continue;
            if (!strcmp((char *)((IMAGE_IMPORT_BY_NAME *)((char *)exe + o->u1.AddressOfData))->Name, fn)) {
                DWORD old; VirtualProtect(&f->u1.Function, 4, PAGE_READWRITE, &old);
                f->u1.Function = (DWORD)my; VirtualProtect(&f->u1.Function, 4, old, &old);
                qlog("iat %s!%s hooked", dll, fn);
            }
        }
    }
}
void tinput_install(void)
{
    iat_hook("KERNEL32.dll", "GetProcAddress", my_gpa);
    iat_hook("ole32.dll", "CoCreateInstance", my_coci);
    iat_hook("USER32.dll", "GetAsyncKeyState", my_gaks);
    CreateThread(0, 0, cmd_thread, 0, 0, 0);
}
