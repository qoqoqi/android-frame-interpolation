# queue (the game hands its picture over) -> shown, for all four ways; the mirror's stamp is joined to the game's own list of (queued, shown)
import glob,os,bisect
q=lambda v,k: sorted(v)[int((len(v)-1)*k)] if v else 0
V=8333333
def lat(f):
    r=[]
    for l in open(f).read().split('\n')[1:]:
        w=l.split()
        if len(w)==3 and int(w[0])>0 and 0<int(w[1])<1<<62: r.append((int(w[0]),int(w[1]),int(w[2])))
    return r
for f in sorted(glob.glob('t/g/r/l_*.txt')):
    n=os.path.basename(f)[2:-4]; L=lat(f); g=[(b[0]-a[0])/1e6 for a,b in zip(L,L[1:])]; s='game gap p50 %.1f p95 %.1f, drawn %.1f ms'%(q(g,.5),q(g,.95),q([(a[2]-a[0])/1e6 for a in L],.5))
    if n.startswith('none'): print(n,s,'| queued -> shown p50 %.1f p95 %.1f'%(q([(a[1]-a[0])/1e6 for a in L],.5),q([(a[1]-a[0])/1e6 for a in L],.95))); continue
    r=[]
    for l in open(f.replace('l_','o_'),encoding='utf8',errors='replace'):
        w=l.split()
        if w and w[0] in('M','R') and len(w)>=4: r.append((int(w[2]),int(w[1]),w[0]))
    r.sort(); r=[x for x in r if x[0]>=r[0][0]+1.5e9]; sh=[a[1] for a in L]; d=[]; back=[]
    for t,st,k in r:
        if k!='R': continue
        if 'tap' in n: d.append((t-st)/1e6); continue
        i=min(range(len(sh)),key=lambda i:abs(sh[i]-st)) if sh else None
        if i is not None and abs(sh[i]-st)<9e6: d.append((t-L[i][0])/1e6); back.append((st-L[i][0])/1e6)
    u=[x for i,x in enumerate(r) if i==0 or x[0]-r[i-1][0]>2e6]; h=[round((b[0]-a[0])/V) for a,b in zip(u,u[1:])]
    print(n,s,'| shown %.1f a second, 16.7 ms steps %d/%d (1:%d 3+:%d)'%(len(u)/((u[-1][0]-u[0][0])/1e9),h.count(2),len(h),h.count(1),sum(x>2 for x in h)),'| queued -> real p50 %.1f p95 %.1f (%d)'%(q(d,.5),q(d,.95),len(d)))
