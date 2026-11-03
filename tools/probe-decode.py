# decode the loader's probe blocks / MMIO strips from averaged camera frames
import cv2, numpy as np, glob, sys
d, t0, t1 = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
import os
fs=[f for f in sorted(glob.glob(d+"/*.jpg")) if t0<float(os.path.basename(f).split("_")[1][:-1])<t1]
acc=np.mean([cv2.imread(f).astype(np.float32) for f in fs],axis=0)
reg=acc[1650:1920]
# green/blue block tops: G or B channel high
m=((reg[:,:,1]>60)|(reg[:,:,0]>60)).astype(np.uint8)
m[:, :]=m; m=cv2.erode(m,np.ones((3,3),np.uint8))
n,lab,st,cen=cv2.connectedComponentsWithStats(m)
blocks=[(st[i][0],st[i][1]+1650,st[i][2],st[i][3]) for i in range(1,n) if st[i][2]>30 and 8<st[i][3]<45]
blocks.sort(key=lambda b:(b[1]//30,b[0]))
print('blocks',blocks)
# fit x: block left = a + c*85*s ; use row 0 blocks
ys=sorted(set(b[1]//10*10 for b in blocks))
row0=[b for b in blocks if abs(b[1]-blocks[0][1])<15]
xs=[b[0] for b in row0]
# screen px scale from block width (70 px)
s=np.median([b[2] for b in blocks])/70.0
x0=min(xs)  # assume col 0 present
cols=[round((x-x0)/(85*s)) for x in xs]
# refine with least squares
A=np.array([[1,c*85] for c in cols]); sol=np.linalg.lstsq(A,np.array(xs),rcond=None)[0]; a,s=sol[0],sol[1]
yrow0=blocks[0][1]
print('scale %.3f a %.1f yrow0 %d'%(s,a,yrow0))
def cam(sx,sy): return a+(sx-10)*s, yrow0+(sy-2985)*s
def lum(sx,sy,w,h):
    x,y=cam(sx,sy); x2,y2=cam(sx+w,sy+h)
    return acc[int(y)+1:int(y2)-1,int(x)+1:int(x2)-1].mean(axis=(0,1))
res=[]
for pid in range(24):
    sx=10+(pid%12)*85; sy=2985+(pid//12)*70
    top=lum(sx+4,sy+4,62,22)
    if top.max()<35: res.append((pid,0)); continue
    bv=[int(lum(sx+b*10+2,sy+34,5,22).mean()) for b in range(7)]
    bits=[x>30 for x in bv]
    res.append((pid,sum(1<<i for i,v in enumerate(bits) if v),'G' if top[1]>top[0] else 'B',bv))
print('hits',res)
for y in (3125,3160):
    v=0
    vals=[]
    for i in range(32):
        L=lum(10+i*44,y,38,30); vals.append(int(L.mean()))
        v=(v<<1)|(1 if L.mean()>30 else 0)
    print('strip',y,hex(v),vals)
