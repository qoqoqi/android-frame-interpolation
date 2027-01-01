import sys
q=lambda v,k: sorted(v)[int((len(v)-1)*k)] if v else 0
V=8333333
for f in sys.argv[1:]:
    M=[list(map(int,l.split()[1:])) for l in open(f,encoding='utf8',errors='replace') if l.startswith('M ')][12:]
    # arrive at want sent latch lead sig
    done=[(m[6]-m[0])/1e6 for m in M if m[6]]; left=[((m[2]-m[6])/1e6, round((m[1]-m[2])/V), (m[6]-m[3])/1e6, m[4]<m[6]) for m in M if m[6]]
    print(f.split('/')[-1],len(M),'NPU done after the queue p50/90/95/100',[round(q(done,k),1) for k in(.5,.9,.95,1)],'handed over at',[round(q([(m[3]-m[0])/1e6 for m in M],k),1) for k in(.5,.9,1)])
    e=[x for x in left if x[3]]; print('  taken before done:',len(e),'NPU end to planned refresh ms, min/p10/p50',[round(q([x[0] for x in e],k),1) for k in(0,.1,.5)],'late among them',[round(x[0],1) for x in e if x[1]>0])
    o=[x for x in left if not x[3]]; print('  taken after done:',len(o),'late',[(round(x[0],1)) for x in o if x[1]>0])
    w=[(m[2]-m[0])/V for m in M]; print('  planned slot after the queue p10/50/90',[round(q(w,k),2) for k in(.1,.5,.9)],'| shown made p50',round(q([(m[1]-m[0])/1e6 for m in M],.5),1))
