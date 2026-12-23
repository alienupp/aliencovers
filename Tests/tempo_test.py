"""Tempo and beat check on songs of known tempo.
Make them with restyle_test.py, then "AlienCoversClaimCheck render <folder>", then:
python tempo_test.py <engine folder> "<folder>;<folder>" "<analysed project>;<analysed project>" """
import sys,json,soundfile as sf,numpy as np
from pathlib import Path
from concurrent.futures import ProcessPoolExecutor
sys.path.insert(0,sys.argv[1])
rd=lambda p,s=90: sf.read(p,dtype="float32",always_2d=True,frames=int(s*44100))[0].T
def one(a):
    import aliencovers_engine as e
    name,mix,dr,t=a; m,d=rd(mix),rd(dr); n=min(m.shape[1],d.shape[1]); bpm,b=e.analyse_tempo(m[:,:n].mean(0),d[:,:n].mean(0)); steady=len(b)>2 and np.ptp(np.diff(b))<1e-6
    b=e.align_beats(b,e.transcribe_drums(d[:,:n])); off=-1
    if t:
        p=60/t*(.5 if bpm>t*1.5 else 1); off=100*np.mean(abs(b/p-np.round(b/p))*p>.04)
    return name,t,bpm,steady,off
if __name__=="__main__":
    J=[]
    for root in sys.argv[2].split(";"):
        for j in sorted(Path(root).glob("*/song.json")):
            w=j.parent.parent/(j.parent.name+".wav")
            if w.exists(): J.append((Path(root).name[:6]+"/"+j.parent.name,w,w.with_suffix(".drums.wav"),json.loads(j.read_text(encoding="utf-8"))["bpm"]))
    for p in sys.argv[3].split(";"):
        p=Path(p); J.append(("* "+p.name[:28],p/"mix.wav",p/"stems/drums.wav",100 if p.name=="split" else 0))
    good=beat=n=0
    with ProcessPoolExecutor(7) as ex:
        for name,t,b,s,off in ex.map(one,J):
            r=bool(t) and any(abs(b/t/f-1)<.004 for f in (1,2,.5)); n+=bool(t); good+=r; beat+=bool(t) and off<5
            print(f"{name:32s} true {t:5.0f} now {b:7.2f} {'steady' if s else 'follows'} {'' if not t else 'beats off %.0f%%'%off}{'' if not t or (r and off<5) else '  <<<'}")
    print(f"tempo right {good}/{n}, beats in the right place {beat}/{n}")
