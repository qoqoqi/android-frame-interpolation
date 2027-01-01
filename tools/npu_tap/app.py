import sys
v=[]
for l in open(sys.argv[1],encoding='utf8',errors='replace'):
    if 'fgsample' in l: v+=[tuple(map(int,x.split())) for x in l.split(': ',1)[-1].strip().split(';') if len(x.split())==2]
d=[round((b[0]-a[0])/1e6,1) for a,b in zip(v,v[1:])]; w=sorted((b-a)/1e6 for a,b in v); print(len(v),'gaps',d[-150:-110],'draw p50 %.1f p95 %.1f ms'%(w[len(w)//2],w[int(len(w)*.95)]))
from collections import Counter; print(Counter(round(x/8.333) for x in d).most_common(6))
