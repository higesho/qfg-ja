# ソース

クエスト・フォー・グローリー日本語化パッチの、自作のプログラムのソースです（MIT ライセンス）。
訳の表、原作のデータ、フォントは入っていません。

- `qfg_jp.c` ほか: Steam 版に同梱の DOSBox 0.74 に読み込ませる `winmm.dll`。ゲームのデータを読む所で日本語の文に差し替え、DOSBox が拡大した画面に日本語を描きます。
- `blast.inc`, `tools/blast.py`: Mark Adler 氏の blast（zlib License）を手直ししたもの。
- `sci0.inc`: 第2作（SCI0）の展開・スクリプトの書き換え・LZEXE の展開。
- 第3作は、メッセージが別のファイル（MESSAGE.MAP / RESOURCE.MSG）に分かれているので、その写しを作って読み替えます。
- `pick.inc`: 第2作の命令の選択窓（F12／右クリック）。今いる場所のスクリプトの命令を、動詞 → 物 の二段の一覧で選び、英語の命令として打ち込みます。命令の表は `tools/cmd0.py`（Said の型から英文を作る）と `tools/cmdtab.py` で作ります。
- `tools/`: データの取り出し、パッチのデータ作り、確認に使う Python の道具。

ビルドには Visual Studio 2022（32 ビットの cl）を使います。`build.bat` でリリース版、`build.bat test` で確認用の版を作ります。
