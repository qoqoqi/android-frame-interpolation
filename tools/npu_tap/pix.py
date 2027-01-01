import numpy as np
from PIL import Image
P=np.asarray(Image.open('t/app/assets/p.png').convert('RGB')).astype(np.int16); g=lambda n:np.fromfile('t/o/out_%s.bin'%n,np.uint8).reshape(1080,1920,4)[...,:3].astype(np.int16)
def best(x):
    r=[]
    for o in range(81): t=P[o:o+1080,4*o:4*o+1920]; r.append((np.abs(x[200:900:7,100:1800:7]-t[200:900:7,100:1800:7]).mean(),o))
    return min(r)
A={}
for n in 'ab':
    for name,x in (('as is',g(n)),('half turn',g(n)[::-1,::-1])):
        e,o=best(x); t=P[o:o+1080,4*o:4*o+1920]; d=np.abs(x[17:]-t[17:]).max(2); print(n,name,'offset',o,'mean error %.3f wrong pixels %d'%(e,(d>0).sum())); A.setdefault(n,o)
m=g('m'); o=(A['a']+A['b'])/2; print('made: between',A['a'],A['b'])
up=np.asarray(Image.open('t/app/assets/p.png').convert('RGB')); import math
x=4*o; y=o; t=np.asarray(Image.fromarray(up).transform((1920,1080),Image.AFFINE,(1,0,x,0,1,y),Image.BILINEAR)).astype(float)
c=(slice(40,1060),slice(40,1880)); ps=lambda u,v:10*math.log10(255**2/((u[c]-v[c])**2).mean()); print('made against the true middle %.1f dB, previous picture against it %.1f dB'%(ps(m.astype(float),t),ps(g('a').astype(float),t)))
Image.fromarray(np.vstack([g('a'),m])[::3,::3].astype(np.uint8)).save('t/o/x.png')
