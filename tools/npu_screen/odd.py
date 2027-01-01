import sys
r=[l.split() for l in open(sys.argv[1]) if l[:2] in('M ','R ')]; r=[[x[0]]+[int(i) for i in x[1:]] for x in r if len(x)==8]; r.sort(key=lambda x:x[2]); V=8333333; n=0; t0=r[0][2]; skip=int(sys.argv[2])
for i in range(skip,len(r)):
    d=(r[i][2]-r[i-1][2])/1e6
    if not 7.3<d<9.4:
        n+=1
        if n<9: print('---'); [print(x[0],'t %.1f'%((x[2]-t0)/1e6),'stamp %.1f'%((x[1]-t0)/1e6),'want %.1f'%((x[3]-t0)/1e6),'sent %.1f'%((x[4]-t0)/1e6),'latch %.1f'%((x[5]-t0)/1e6),'done %.1f'%((x[7]-t0)/1e6) if x[7] else '','lead',x[6]) for x in r[max(0,i-3):i+3]]
print(n)
