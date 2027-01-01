import sys,glob,os
q=lambda v,k: sorted(v)[int((len(v)-1)*k)] if v else 0
for f in sorted(glob.glob('d/vs/o_*.txt')):
    t=open(f,encoding='utf8',errors='replace').read().split('\n'); rows=[]
    for l in t:
        w=l.split()
        if w and w[0] in 'RM' and len(w)>=4: rows.append((int(w[2]),int(w[1]),w[0]))
    if not rows: print(os.path.basename(f),[l for l in t if 'shown' in l]); continue
    rows.sort(); z=rows[0][0]+float(sys.argv[1] if len(sys.argv)>1 else .7)*1e9; rows=[x for x in rows if x[0]>=z]; d=[(b[0]-a[0])/1e6 for a,b in zip(rows,rows[1:])]; r=[(a-s)/1e6 for a,s,k in rows if k=='R']; m=[(a-s)/1e6 for a,s,k in rows if k=='M']
    print(os.path.basename(f),'shown',len(rows),'real',len(r),'made',len(m),'| 8.3 ms steps %d/%d'%(sum(7.3<x<9.4 for x in d),len(d)),'| stamp -> made p50 %.1f p95 %.1f, real p50 %.1f p95 %.1f'%(q(m,.5),q(m,.95),q(r,.5),q(r,.95)))
