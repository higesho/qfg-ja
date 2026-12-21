# QG2（SCI0）で訳さない文字列: ゲームが比べる・組み立てに使う・デバッグ用
import re

IDENT = re.compile(r'^(?:[a-z]+[A-Z0-9][A-Za-z0-9]*|[A-Z]+[a-z]+[A-Z][A-Za-z0-9]*| [A-Z][A-Za-z]+)$')   # camelCase・CamelCase・頭に空白の識別子
KEEP_IDS = {
    # 0: パーサーの内部・デバッグ・複数形の語尾
    'QG2:S:0:2195', 'QG2:S:0:21b6', 'QG2:S:0:21bb', 'QG2:S:0:21c0', 'QG2:S:0:21f5', 'QG2:S:0:2202', 'QG2:S:0:2211',
    'QG2:S:0:2234', 'QG2:S:0:226d', 'QG2:S:0:229f',
    # 2: 主人公の名前の既定（書き出しの名前に入る）
    'QG2:S:2:11ae',
    # 700: 方角の字の並び
    'QG2:S:700:1ed4',
    # 997: メニューから入力欄に入れる語
    'QG2:S:997:ac5', 'QG2:S:997:acb', 'QG2:S:997:ad2', 'QG2:S:997:ada', 'QG2:S:997:ae5', 'QG2:S:997:af1',
}
KEEP_SCRIPTS = {'99', '948', '255', '943', '952'}       # デバッグ用
KEEP_IDS |= {'QG2:T:700:2', 'QG2:T:700:6', 'QG2:S:92:403'}


def keep(uid, en):
    p = uid.split(':')
    if p[2] in KEEP_SCRIPTS: return True
    if uid in KEEP_IDS: return True
    if IDENT.match(en): return True
    return False
