import sys
q=lambda v,k: sorted(v)[int((len(v)-1)*k)] if v else 0
V=8333333
for f in sys.argv[1:]:
    t=open(f,encoding='utf8',errors='replace').read().split('\n'); r=[l.split() for l in t if l[:2] in('M ','R ')]; r=[[x[0]]+[int(i) for i in x[1:]] for x in r if len(x)==9]; 
    if not r: print(f,[l for l in t if l][-6:]); continue
    z=r[0][2]+float(__import__("os").environ.get("SKIP","1.2"))*1e9; r=[x for x in r if x[2]>=z]; d=[(b[2]-a[2])/V for a,b in zip(r,r[1:])]
    e=lambda k,i:[(x[2]-x[i])/1e6 for x in r if x[0]==k and x[i]]
    print(f.split('o_')[-1],'shown %d in %.1f s, steps %d/%d, late %d'%(len(r),(r[-1][2]-r[0][2])/1e9,sum(.88<x<1.13 for x in d),len(d),sum(x[2]>x[3]+V/2 for x in r)),'| drawn -> made p50 %.1f p95 %.1f, real p50 %.1f p95 %.1f | source stamp -> real p50 %.1f | drawn -> source stamp p50 %.1f'%(q(e('M',8),.5),q(e('M',8),.95),q(e('R',8),.5),q(e('R',8),.95),q(e('R',1),.5),q([(x[1]-x[8])/1e6 for x in r if x[8]],.5)))
