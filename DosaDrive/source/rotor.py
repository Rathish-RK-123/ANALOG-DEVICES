from core import *
R='02_Rotor'
def put(name,s,e=(0,0,0),mat='PA6',color='teal',o='Z',note=''):save('R'+name,s,R,mat,color,e,o,note)
def steel(name,s,e,note):put(name,s,e,'SS304','silver',note=note)
shaft=sub(cyl(0,0,0,98,4),box(-5,3,20,5,6,46),box(-5,3,66,5,6,99))
steel('01-spindle',shaft,(0,0,-15),'8 x 98, two flats on +Y')
for j in range(2):
 a=13.5+34*j;f=2*j-1
 plate=add(box(-40.5,-10,a,40.5,10,a+5),cyl(0,0,a,a+5,15),*[cyl(x,0,a,a+5,10) for x in (-40.5,40.5)])
 for x in (-40.5,40.5):
  b=a+5 if j else a-5.2
  plate=add(plate,cyl(x,0,b,b+5.2,8))
 for x,r in [(0,4.08),(21,2.18),(-21,2.18),(40.5,4.01),(-40.5,4.01)]:plate=sub(plate,cyl(x,0,8.9 if abs(x)>30 else 7,57.1 if abs(x)>30 else 59,r))
 put('0'+str(j+2)+'-cheek',plate,(0,0,f*82),o='Z' if j else '-Z')
 b=52.5 if j else 7.25
 put('0'+str(j+4)+'-thrust',ring(0,0,b,b+6.25,5.65,4.12),(0,0,f*105))
hub=add(cyl(0,0,18.5,47.5,14),box(-21,-7,18.5,21,7,47.5),*[cyl(x,0,18.5,47.5,7) for x in (-21,21)])
for j in range(2):
 x=21*(1-2*j)
 hub=sub(hub,cyl(x,0,17,49,2.2))
 hub=lock(hub,0,25+16*j,4,10,3,8,17 if not j else 49,R,'R0'+str(7+j))
 put('09-'+str(j)+'-tie',screw(x,0,13.5,4,43),(0,0,-120),'SS','dark',note='M4 x 43 socket head')
 put('10-'+str(j)+'-tie-nut',nut(x,0,54.1,4),(0,0,120),'SS','silver',note='M4 hex')
put('06-lock',sub(hub,cyl(0,0,17,49,4.05)))
for side,x in zip('AB',(-40.5,40.5)):
 e=x*.45
 steel(side+'-pin',cyl(x,0,9,57,4),(e,0,-30),'8 x 48 smooth')
 for i in range(4):
  z=19+7*i
  put(side+str(i+1)+'-608ZZ',ring(x,0,z,z+7,11,4),(e,0,(i-1.5)*25),'608ZZ','silver',note='8 x 22 x 7')
 for i,z in enumerate([18.5,47]):
  steel(side+'-shim'+str(i+1),ring(x,0,z,z+.5,5.7,4.05),(e,0,(-1+2*i)*60),'8.1 x 11.4 x 0.5')
finish('rotor')
