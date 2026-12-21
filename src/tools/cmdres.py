# said0.py / cmd0.py 用: SCI0 のリソースを tools/sci.py の Game0 で読む（kq-ja の sciresource.Game と同じ口）
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sci
class Game:
    def __init__(self, d): self.g = sci.Game0(d)
    def read(self, t, n): return self.g.get(t, n)
    def numbers(self, t): return self.g.list(t)
