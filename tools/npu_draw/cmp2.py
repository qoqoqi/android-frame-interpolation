import numpy as np,os; os.chdir(os.path.dirname(os.path.abspath(__file__))+'/d'); G=[(6,10,'s3f'),(12,20,'s2'),(23,40,'s1'),(45,80,'s0'),(45,80,'mot')]; r=lambda c,k:np.fromfile(f'{c}{k}.bin',np.uint8).reshape(1080,1920,4)[...,:3].astype(float); P=lambda a,b:10*np.log10(65025/max(1e-3,((a-b)**2).mean())); S=[]
for k in range(11):
    if not os.path.exists(f'w{k}.bin'): break
    w=np.fromfile(f'w{k}.bin',np.float32); z=np.load(f'r{k}.npz'); s=''; at=0
    for h,wd,n in G:
        a=w[at:at+h*wd*4].reshape(h,wd,4); at+=80*45*4; b=z[n].astype(float); e=np.hypot(*(a-b)[...,:2].T).T; s+=f' {n} {100*(e<.26).mean():.0f}%'+(f'(cost {np.abs(a-b)[...,2:].max():.4f})' if n in('s3f','mot') else '')
    at=80*45*24
    for n in('p1','pk'): a=w[at:at+90*160*4].reshape(90,160,4); at+=90*160*4; b=z[n].astype(float); e=np.hypot(*(a-b)[...,:2].T).T; s+=f' {n} {100*(e<.26).mean():.0f}%'
    o,g,t=r('o',k),r('g',k),r('t',k); S.append((P(o,g),P(g,t),P(o,t))); print(k,s,'| HVX-GPU %.1f dB, truth GPU %.2f HVX %.2f'%S[-1])
print('mean',np.round(np.mean(S,0),3))
