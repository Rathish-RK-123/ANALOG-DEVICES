from core import *
H='01_Head'; G='03_Reduction'
bolts=[(-48,48),(-48,-54),(96,48),(96,-54),(20,48),(-2,-54)]
lugs=[(-76,0),(13,65),(13,-65)]
def put(name,s,e=(0,0,0),mat='PETG',color='navy',o='Z',note=''):save('H'+name,s,H,mat,color,e,o,note)
def ins(x,y,z,name,group,e):
 save(name,ring(x,y,z,z+6,3,2),group,'Brass','gold',e,note='M4 insert OD6 L6, finished envelope')
def jaw(gap,side):
 # True circular constant section to tangent at 82.5 deg
 R=51.5+gap
 def layer(r,a,b):
  s=CY(gp_Ax2(P(0,0,a),gp_Dir(0,0,1)),66,b-a,radians(112.5)).Shape()
  s=add(spin(s,0,0,67.5),cyl(14,65,a,b,10.5))
  s=sub(s,cyl(0,0,a-1,b+1,r),box(-80,-5,a-1,40,.1,b+1))
  # tangent clearance past the circular land
  w=spin(box(0,0,a-1,45,r,b+1),0,0,-7.5)
  return sub(s,w)
 q=add(layer(R,21,45),layer(R-1.6,18,21),layer(R-1.6,45,48))

 q=sub(q,cyl(14,65,17,49,6.62))
 q=add(q,box(-76,.1,18,-62,8.5,32.85),cyl(-76,0,18,32.85,9.5))
 q=sub(q,cyl(-76,0,16,50,3.13))
 if side<0:q=spin(q,0,0,180,33,(1,0,0))
 return q
def tracks(g):
 for side,label in [(1,'U'),(-1,'L')]:
  put('03'+label+'-track-'+str(g),jaw(g,side),(-10,side*53,0),'PA6','teal','Z' if side==1 else '-Z',f'Gap {g} mm')
 finish('jaws'+str(g))
def plates():
 front=add(cyl(0,0,0,8,20),box(-76,-10,0,0,10,8),*[poly([(-10,0),(10,0),(23,j*65),(3,j*65)],0,8) for j in [-1,1]])
 rear=add(box(-67,-68,58,103,68,66),box(-76,-11,58,-60,11,66))
 front=sub(front,cyl(0,0,-1,9,8.7),cyl(0,0,-1,7,11.02))
 rear=sub(rear,cyl(0,0,57,68,8.7),cyl(0,0,59,67,11.02),cyl(56,0,59,67,11.02))
 for i,(x,y) in enumerate(lugs):
  # posts to track, recessed fasteners
  front=add(front,cyl(x,y,0,18 if i else 17.85,10.7))
  rear=add(rear,cyl(x,y,48 if i else 48.15,66,10.7))
  front=sub(front,cyl(x,y,-1,20,3.17),cyl(x,y,-1,12,7.3))
  rear=sub(rear,cyl(x,y,46,67,3.17),hexp(x,y,54,67,10.35,30))
  L=50 if i else 55
  pre='04'+str(i)
  put(pre+'-bolt',screw(x,y,11.0,6,L),(0,0,-151),'SS','dark',note=f'M6 x {L} socket head')
  for k,z in enumerate([11.0,54]):put(pre+'-w'+str(k),ring(x,y,z,z+1.0,5,3.2),(0,0,(-132,96)[k]),'SS','silver',note='6.4 x 10 x 1.0')
  put(pre+'-nut',nut(x,y,57.5,6),(0,0,112),'SS','silver',note='M6 hex')
  if i:put('05'+str(i)+'-cam',sub(cyl(14,y,18,48,6.5),cyl(x,y,17,50,3.1)),(-10,53*(1 if y>0 else -1),-43),'PA6','gold')
 for i,(x,y) in enumerate(bolts):
  rear=sub(rear,cyl(x,y,59.8,67,3))
  ins(x,y,60,'G60-'+str(i),G,(0,0,-10))
 for j,k in enumerate([1,-1]):
  x=77;y=k*(48-x*sin(radians(7.5)))/cos(radians(7.5))
  def align(s):return spin(s,x,y,-k*7.5)
  for h,(a,b) in enumerate([(21,32.5),(33.5,58)]):
   q=box(x-10,y-20,a,x+10,y+20,b)
   q=sub(q,CY(gp_Ax2(P(x-12,y,33),gp_Dir(1,0,0)),7.1,24).Shape())
   for dy in [-14,14]:q=sub(q,cyl(x,y+dy,a-1,b+1,2.25))
   put('06'+str(j)+('Base' if h else 'Cap'),align(q),(24,0,0 if h else -54),'PETG','coral' if h==0 else 'navy','Z' if h==0 else '-Z')
  for f,dy in enumerate([-14,14]):
   X,Y=xy(dy,90-k*7.5,x,y)
   rear=sub(rear,cyl(X,Y,57,67,3))
   ins(X,Y,58,'H07'+str(j)+str(f),H,(24,0,21))
   put('08'+str(j)+str(f),screw(X,Y,21,4,45),(24,0,-92),'SS','dark',note='M4 x 45 socket head')
 put('01-bridge',front,(0,0,-105))
 put('02-bulkhead',rear,(0,0,64),o='-Z')
 for i,a in enumerate([0,59]):put('09'+str(i)+'-608ZZ',ring(0,0,a,a+7,11,4),(0,0,[ -128,87][i]),'608ZZ','silver',note='8 x 22 x 7')
 finish('plates')
if __name__=='__main__':
 if sys.argv[1]=='plates':plates()
 else:tracks(float(sys.argv[1]))
