from core import *
from shapely.geometry import Polygon
from shapely import affinity
G='03_Reduction'
t=degrees(atan2(-36,-27))
# N, transverse module, face, x,y,z, phase at first face, hand, backlash
data={15:(1.5,14,29,-36,88,t+192,-1,.26),45:(1.5,14,56,0,88,t,1,.26),14:(2,18,56,0,68,180+180/14,1,.32),42:(2,18,0,0,68,0,-1,.32)}
def prof(n):
 m,b,x,y,z,phase,sign,lash=data[n]
 R=n*m*.5;root=R-1.3*m;tip=R+m;base=R*cos(radians(25))
 def half(r):
  a=acos(min(1,base/r));p=radians(25)
  return 90/n+degrees(tan(p)-p-tan(a)+a-lash/(4*R))
 rr=np.linspace(max(base,root+.12*m),tip,10)
 flank=[(root,half(rr[0])+.75*180/n/10)]+[(float(r),half(r)) for r in rr]
 tooth=[(r,-a) for r,a in flank]+[(tip,0)]+flank[::-1]+[(root,180/n)]
 assert half(tip)>0
 return [xy(r,i*360/n+a) for i in range(n) for r,a in tooth]
def twist(n,h):
 m,b,x,y,z,phase,sign,lash=data[n]
 return phase+sign*degrees(min(h,b-h)*tan(radians(25))/(n*m/2))
def check(a,c):
 m,b,x,y,z,*_=data[a];X,Y=data[c][2:4]
 p,q=Polygon(prof(a)),Polygon(prof(c))
 best=100
 for h in np.linspace(0,b/2,7):
  for i in range(61):
   u=affinity.rotate(p,twist(a,h)+360/a*i/60,origin=(0,0));v=affinity.translate(affinity.rotate(q,twist(c,h)-360/c*i/60,origin=(0,0)),X-x,Y-y)
   best=min(best,u.distance(v))
 print('mesh',a,c,best,flush=True)
 assert best>.035
 return best
def wheel(n):
 m,b,x,y,z,phase,sg,lash=data[n]
 ps=prof(n);ws=[]
 for h in np.linspace(0,b,9):
  t=radians(twist(n,h));u,v=cos(t),sin(t)
  ws.append(wire([(u*i-v*j+x,v*i+u*j+y) for i,j in ps],z+h))
 def loft(rows):
  l=BRepOffsetAPI_ThruSections(True,False,1e-6);l.CheckCompatibility(False);l.SetMaxDegree(5)
  for w in rows:l.AddWire(w)
  l.Build();return l.Shape()
 a=loft(ws[:5]);b2=loft(ws[4:])
 print(n,'loft',flush=True)
 s=add(a,b2)
 print(n,'fused',flush=True)
 if n==15:
  s=add(s,cyl(x,y,102,109.5,9))
  s=move(s,0,-y,0);s=lock(s,x,105.8,3,6,2,5.1,111,G,'G15');s=move(s,0,y,0)
  s=sub(s,cyl(x,y,87,112,2.55))
 if n==42:
  s=add(s,cyl(x,y,86,98,13))
  s=lock(s,0,92,4,10,3,7.6,100,G,'G42')
  s=sub(s,sub(cyl(0,0,67,99,4.07),box(-5,3.07,66,5,6,100)))
 if n==14:
  s=sub(add(s,hexp(x,y,86,101.8,16)),cyl(x,y,66,104,4))
 if n==45:s=sub(s,hexp(x,y,87,103,16.35))
 save('G'+str(n)+'-herringbone',s,G,'PA6',{15:'coral',45:'teal',14:'coral',42:'teal'}[n],(0,0,{15:54,45:54,14:0,42:0}[n]),note=f'{n}T m{m} b{b} helix 25')
 finish('gear'+str(n))
if __name__=='__main__':
 if sys.argv[1]=='check':(temp/'lash.txt').write_text(str([check(15,45),check(14,42)]))
 else:wheel(int(sys.argv[1]))
