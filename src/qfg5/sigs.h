/* 検索式フックのパターン（tools/mksig.py が Steam 版 QfG5.exe の .text から作る。手で直さない）
   pat: 伏せ字付きバイト列、off: 一致位置から目的の位置までの距離
   kind 0: その位置、1: その位置の 4 バイト値、2: その位置の call の行き先 */
#pragma once
typedef struct { const char *name, *pat; int off, kind; } Sig;
enum { S_QGM_PARSE, S_F_WIDTH, S_F_WIDTHN, S_F_FIT, S_F_DRAW, S_F_DRAWN, S_TM_WRAP, S_TM_HEIGHT, S_MV_PLAY, S_MV_UPDATE, S_COUNT };
#ifdef QJP_SIGS_TABLE
static const Sig g_sigs[S_COUNT] = {
    { "QGM_PARSE", "81 ec 08 03 00 00 53 55 8b ac 24 14 03 00 00 8b", 0, 0 },   /* Steam 004d5ad0 */
    { "F_WIDTH", "56 8b 71 04 8b 4c 24 08 57 8b 7e 08 33 c0 8a 01", 0, 0 },   /* Steam 004cbac0 */
    { "F_WIDTHN", "55 56 57 8b 79 04 8b 4c 24 14 8b 6f 08 8b f5 f7", 0, 0 },   /* Steam 004cbb00 */
    { "F_FIT", "53 55 56 8b 74 24 10 57 8b 79 04 33 c9 33 ed 8b", 0, 0 },   /* Steam 004cbb40 */
    { "F_DRAW", "83 ec 30 53 55 8b 44 24 44 56 8b 71 04 89 4c 24", 0, 0 },   /* Steam 004cbb80 */
    { "F_DRAWN", "83 ec 30 53 55 8b 44 24 48 56 8b 71 04 89 4c 24", 0, 0 },   /* Steam 004cc3d0 */
    { "TM_WRAP", "8b 44 24 08 8b 54 24 0c 56 57 8b 7c 24 0c 50 8b", 0, 0 },   /* Steam 004cce00 */
    { "TM_HEIGHT", "8b 44 24 04 8b 54 81 18 8b 44 91 04 8b 48 04 8b", 0, 0 },   /* Steam 004ccee0 */
    { "MV_PLAY", "6a ff 68 ?? ?? ?? ?? 64 a1 00 00 00 00 50 64 89 25 00 00 00 00 81 ec 4c", 0, 0 },   /* Steam 00493830 */
    { "MV_UPDATE", "64 a1 00 00 00 00 6a ff 68 ?? ?? ?? ?? 50 64 89 25 00 00 00 00 83 ec 28 56 8b f1 83", 0, 0 },   /* Steam 00493c40 */
};
#endif
