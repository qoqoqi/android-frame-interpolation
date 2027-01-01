"""the drawing step's inputs (A, B, near.comp, mix.comp) and the GPU's own picture, 12 pairs of six videos"""
import sys; sys.path[:0]=['motion','tools','../vrs/tools/quality']; sys.path.append('../venv-fg/Lib/site-packages')
import numpy as np, mplan, oracle_vk; from pathlib import Path
O=Path('../hvx/d'); W,H=1920,1080; x=np.load('../build-q/once.npy',mmap_mode='r'); nm=np.load('../build-q/once-names.npy'); N=np.concatenate([np.load(f'../omni/t/n-1080-{p}.npy') for p in(0,1)])
p=mplan.fine(W,H); M=next(o for o in p.ops if isinstance(o,mplan.Dispatch) and o.kernel=='mid'); print('mid',M.tex,M.out,M.i,M.f,[p.images[t] for t in M.tex])
hs=[]
for o in(M.out,M.tex[2],M.tex[3]): h=oracle_vk.Host(Path('../omni/t/spv')); h.load(mplan.fine(W,H),output=o); hs.append(h)
pick=[]
for g in dict.fromkeys(map(str,nm)):
    c=[tuple(n) for n in N if str(nm[n[0]])==g]; pick+=[c[len(c)//4],c[3*len(c)//4]] if len(c)>1 else c
R=[]
for k,(i,j) in enumerate(pick):
    f=np.ascontiguousarray(x[i]); [h.reset() for h in hs]
    for q in range(j+1): out=[np.array(h.run(f[2*q],f[2*q+2])) for h in hs]
    o,near,how=out; f[2*j].tofile(O/f'a{k}.bin'); f[2*j+2].tofile(O/f'b{k}.bin'); f[2*j+1].tofile(O/f't{k}.bin'); o.tofile(O/f'g{k}.bin'); near.astype(np.float32).tofile(O/f'n{k}.bin'); how.tofile(O/f'h{k}.bin')
    hw=how.astype(float)/255; print(k,nm[i],near.shape,how.shape,'max |v| px x %.0f y %.0f'%(3*np.abs(near[...,0]).max(),3*np.abs(near[...,1]).max()),'cells: untrusted %.1f%% fixed %.1f%% border %.1f%% caption %.1f%%'%tuple(100*np.mean(m) for m in(hw[...,0]>0,hw[...,1]>0,(hw[...,3]>.05)&(hw[...,3]<.2),hw[...,3]>.2)))
    E=np.pad(how[...,[0,1,3]].max(-1)>0,1,mode='edge'); flag=E[:-1,:-1]|E[1:,:-1]|E[:-1,1:]|E[1:,1:]; v=np.pad(near[...,:2],((1,1),(1,1),(0,0)),mode='edge')*3
    # 32-pixel chunks x 12 rows between cell centres
    c=lambda i:(np.array([(i*32+.5)/12+.5,(i*32+31.5)/12+.5])).astype(int); slow=whole=n=0
    for r in range(91):
        for q in range(60):
            l,h_=c(q); s=flag[r,l:h_+1].any(); vv=v[r:r+2,l:h_+2].reshape(-1,2); slow+=s; whole+=(not s) and (np.floor(vv.min(0))==np.floor(vv.max(0))).all() and (np.floor(-vv.min(0))==np.floor(-vv.max(0))).all(); n+=1
    R.append((slow/n,whole/n))
print('chunks needing the rules %.1f%%, plain with one whole-pixel shift %.1f%%, plain with varying shift %.1f%%'%(*(100*np.mean(R,0)),100-100*np.sum(np.mean(R,0)))); print(np.round(100*np.array(R)))
