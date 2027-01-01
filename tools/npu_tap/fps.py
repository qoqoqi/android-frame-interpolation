import glob,sys
q=lambda v,k: sorted(v)[int((len(v)-1)*k)] if v else 0
for f in sorted(glob.glob(sys.argv[1]+'/l_*.txt')):
    L=[list(map(int,l.split())) for l in open(f).read().split('\n')[1:] if len(l.split())==3]; L=[x for x in L if x[0]>0 and 0<x[1]<1<<62]
    if len(L)<5: print(f,'too few'); continue
    g=[(b[0]-a[0])/1e6 for a,b in zip(L,L[1:])]; print(f.split('l_')[-1][:-4],'game %.1f fps, gap p50 %.1f p95 %.1f max %.1f | queued -> shown by itself p50 %.1f p95 %.1f'%(1000*len(g)/sum(g),q(g,.5),q(g,.95),max(g),q([(a[1]-a[0])/1e6 for a in L],.5),q([(a[1]-a[0])/1e6 for a in L],.95)))
