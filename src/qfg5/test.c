/* テスト版だけの機能（build.bat test）
 *  - 窓の題名を「QFJP5-TEST <pid>」にする（他の窓と区別して撮影・操作するため）
 *  - 描いた文字列を QG5_JP\drawn.txt に書く（同じ文字列は一度だけ）
 */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

const char *qjp_dir(void);
void qlog(const char *fmt, ...);

static FILE *g_drawn;
static uint32_t g_seen[1 << 16];
void test_drawn(const uint8_t *s, int n, int x, int y)
{
    uint32_t h = 2166136261u; int i, len = 0;
    for (i = 0; (n < 0 || i < n) && s[i]; i++) { h ^= s[i]; h *= 16777619u; len++; }
    if (!len) return;
    if (g_seen[h & 0xFFFF] == h) return;
    g_seen[h & 0xFFFF] = h;
    if (!g_drawn) {
        char p[MAX_PATH]; sprintf(p, "%sdrawn.txt", qjp_dir());
        g_drawn = fopen(p, "wb");
        if (!g_drawn) return;
    }
    fprintf(g_drawn, "%d,%d\t", x, y);
    fwrite(s, 1, len, g_drawn);
    fputs("\r\n", g_drawn); fflush(g_drawn);
}

static BOOL CALLBACK enum_cb(HWND w, LPARAM l)
{
    DWORD pid = 0; char cls[64];
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() && GetClassNameA(w, cls, sizeof cls) && !strcmp(cls, "Quest for Glory V")) {
        char t[64]; sprintf(t, "QFJP5-TEST %lu", pid);
        SetWindowTextA(w, t);
        *(int *)l = 1;
    }
    return TRUE;
}
static DWORD WINAPI title_thread(LPVOID p)
{
    int i;
    for (i = 0; i < 600; i++) {
        int done = 0;
        EnumWindows(enum_cb, (LPARAM)&done);
        Sleep(done ? 2000 : 200);
    }
    return 0;
}
void tinput_install(void);
void test_install(void)
{
    CreateThread(0, 0, title_thread, 0, 0, 0);
    tinput_install();
}
