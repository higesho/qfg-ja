# all QGM texts -> work/qgm_all.json : list of {src,room,idx,hdr,au,text}
import sys,os,json,struct
sys.path.insert(0,os.path.dirname(__file__))
from spk import spk
from qgm import parse
G='../../QG5-/DATA/'
def load_all():
    out={}
    for fn in ['CDN.SPK','HDN.SPK']:
        f=open(G+fn,'rb')
        for rid,o,sz in spk(G+fn)[5]:
            f.seek(o);out[(fn,rid)]=f.read(sz)
    for n in os.listdir(G+'Qgm'):
        out[('loose',int(n.split('.')[0]))]=open(G+'Qgm/'+n,'rb').read()
    return out
if __name__=='__main__':
    rows=[]
    for (src,rid),d in sorted(load_all().items(),key=lambda x:(x[0][1],x[0][0])):
        ver,cnt,w,recs,p=parse(d)
        for i,r in enumerate(recs):
            rows.append(dict(src=src,room=rid,idx=i,hdr=r['h'].hex(),au=[a.decode('latin1') for a in r['au']],text=r['t'].decode('latin1')))
    json.dump(rows,open('work/qgm_all.json','w',encoding='utf-8'),ensure_ascii=False,indent=0)
    import collections
    c=collections.Counter(ch for r in rows for ch in r['text'] if not (ch.isalnum() or ch in ' .,\'"!?-'))
    print(len(rows));print(c.most_common(60))
