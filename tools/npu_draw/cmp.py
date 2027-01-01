import numpy as np,sys,os; r=lambda c,k:np.fromfile(f'{c}{k}.bin',np.uint8).reshape(1080,1920,4)[...,:3].astype(float); P=lambda a,b:10*np.log10(65025/max(1e-3,((a-b)**2).mean())); os.chdir(os.path.dirname(os.path.abspath(__file__))+'/d'); S=[]
for k in range(11):
    if not os.path.exists(f'o{k}.bin'): break
    o,g,t=r('o',k),r('g',k),r('t',k); d=np.abs(o-g).max(-1); S.append((P(o,g),P(g,t),P(o,t),(d>2).mean()*100,(d>16).mean()*100)); print(k,'HVX-GPU %.1f dB | truth GPU %.2f HVX %.2f | off by >2: %.2f%% >16: %.2f%% max %d'%(*S[-1],d.max()))
print('mean',np.round(np.mean(S,0),3))
