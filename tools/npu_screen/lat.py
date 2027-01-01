import sys
q=lambda v,k: sorted(v)[int((len(v)-1)*k)] if v else 0
for f in sys.argv[1:]:
    r=[l.split() for l in open(f,encoding='utf8',errors='replace') if l[:2] in('M ','R ')]; r=[[x[0]]+[int(i) for i in x[1:]] for x in r if len(x)==8][40:]
    for k in 'MR':
        v=[x for x in r if x[0]==k]; p=lambda g:'%.1f/%.1f/%.1f'%(q([g(x)/1e6 for x in v],.05),q([g(x)/1e6 for x in v],.5),q([g(x)/1e6 for x in v],.95))
        sg=[x for x in v if x[7]]
        if sg: print("   done->shown min %.1f ms, done after latch %d of %d"%(min(x[2]-x[7] for x in sg)/1e6,sum(x[7]>x[5] for x in sg),len(sg)))
        print(f[-12:],k,'stamp->sent',p(lambda x:x[4]-x[1]),'sent->latch',p(lambda x:x[5]-x[4]),'latch->shown',p(lambda x:x[2]-x[5]),'stamp->shown',p(lambda x:x[2]-x[1]),'late vs plan',p(lambda x:x[2]-x[3]))
    V=8333333; d=[]
    for x in r:
        if x[0]=='M': d.append((x[3]-(x[6]-3)*V-10.25e6-x[4])/1e6)
    print('   room at 3 refreshes p5 %.1f p50 %.1f p95 %.1f, in time %d/%d'%(q(d,.05),q(d,.5),q(d,.95),sum(y>0 for y in d),len(d)))
