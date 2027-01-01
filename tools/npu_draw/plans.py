import sys; sys.path[:0]=['../dll-engine/motion']; import mplan,device,copy
p=mplan.fine(1920,1080); print([i for i in dir(p) if i[0]!='_']); ops=list(p.ops); open('now.bin','wb').write(device.encode(p))
keep=[o for o in ops if not(isinstance(o,mplan.Dispatch) and o.kernel=='mid')]; print(len(ops),len(keep)); q=mplan.Plan(p.W,p.H,p.images,keep); open('rest.bin','wb').write(device.encode(q))
