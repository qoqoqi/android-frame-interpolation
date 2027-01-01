"""for each pair of dump.py: what the engine remembered from the pair before (hist 11, field 32), and the GPU's steps to compare with"""
import sys; sys.path[:0]=['motion','tools']; sys.path.append('../venv-fg/Lib/site-packages')
import numpy as np, mplan, oracle_vk; from pathlib import Path
O=Path('../hvx/d'); W,H=1920,1080; x=np.load('../build-q/once.npy',mmap_mode='r'); nm=np.load('../build-q/once-names.npy'); N=np.concatenate([np.load(f'../omni/t/n-1080-{p}.npy') for p in(0,1)])
IM={'hist':11,'vprev':32,'look':21,'s3':12,'s3f':13,'s2':14,'s1':15,'s0':16,'mot':18,'p1':28,'pk':32,'fix':34,'cut':19}
pl=lambda:mplan.fine(W,H)
H_={}
for k,o in IM.items():
    if o in H_: continue
    h=oracle_vk.Host(Path('../omni/t/spv')); h.load(pl(),output=o); H_[o]=h
pick=[]
for g in dict.fromkeys(map(str,nm)):
    c=[tuple(n) for n in N if str(nm[n[0]])==g]; pick+=[c[len(c)//4],c[3*len(c)//4]] if len(c)>1 else c
for k,(i,j) in enumerate(pick):
    f=np.ascontiguousarray(x[i]); [h.reset() for h in H_.values()]; prev=None
    for q in range(j+1):
        last=q==j
        if last: prev={o:(np.zeros_like(out[o]) if 0 else out[o]) for o in (11,32)} if j else None
        out={o:np.array(h.run(f[2*q],f[2*q+2])) for o,h in H_.items()}
    z=lambda a:a.astype(np.float32)
    hist=z(prev[11]) if prev else np.zeros((45,80,4),np.float32); vp=z(prev[32]) if prev else np.zeros((90,160,4),np.float32)
    np.concatenate([hist.ravel(),vp.ravel()]).tofile(O/f's{k}.bin')
    np.savez(O/f'r{k}.npz',**{n:out[o] for n,o in IM.items()}); print(k,j,{n:out[o].shape for n,o in IM.items()} if k==0 else '', 'cut',out[19][0,0])
