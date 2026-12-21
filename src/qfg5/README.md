# クエスト・フォー・グローリーV 日本語化 DLL のソース

Quest for Glory V: Dragon Fire（Windows 版、QfG5.exe）用の `wsock32.dll`（代理 DLL）です。I〜IV の `winmm.dll` とは別のものです。

- `qjp.c` … 本体。QGM（文の表）を読み込むところで訳した文に差し替え、フォントの幅・描画・折り返し・行の高さの関数を置き換えて、日本語を GDI で描きます。オープニングのムービー（01.MOV）の再生中は、映像の下の帯に字幕を描きます。
- `sigs.h` … フックする関数の場所をバイト列で探すための表（`tools/mksig.py` が作る）。
- `proxy.c` / `proxy.def` … 本物の wsock32.dll へ全部のエクスポートを転送します。
- `test.c` / `tinput.c` … 試験版だけに入るコード（`build.bat test`）。

訳の表（`QG5_JP\text.tsv`）、字幕（`movie01.tsv`）、フォントはリポジトリに入っていません。配布 zip に入っています。

`tools/` … QGM と SPK を読む道具（`qgm.py`、`spk.py`、`extract.py`）、訳の表を作る `make_tsv.py`、試験用の起動と入力の道具。
