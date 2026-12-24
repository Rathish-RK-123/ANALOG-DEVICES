from housing import *
def dry(name,s,e,mat='PETG',col='navy',o='Z',note=''):save('G'+name,s,G,mat,col,e,o,note)
wall=sub(box(-54,-60,66,102,54,110),box(-46,-55,65,94,46,111))
lid=add(box(-54,-60,110,102,54,118),cyl(56,0,104,110,15))
lid=sub(lid,cyl(56,0,103,111,11.02),cyl(56,0,103,114,6),cyl(29,-36,109,119,11.3))
for i,(x,y) in enumerate(bolts):
 wall=add(wall,cyl(x,y,66,110,6))
 wall=sub(wall,cyl(x,y,65,111,2.25))
 lid=sub(lid,cyl(x,y,109,119,2.25),cyl(x,y,112,119,4.25))
 dry('50-'+str(i),screw(x,y,112,4,50,True),(0,0,154),'SS','dark',note='M4 x 50 socket head')
for i,(x,y) in enumerate([(29+j*15.5,-36+k*15.5) for j in [-1,1] for k in [-1,1]]):
 lid=sub(lid,cyl(x,y,109,119,1.72))
 dry('70-'+str(i),screw(x,y,110,3,12),(0,0,84),'SS','dark',note='M3 x 12, 4 engagement')
wall=sub(wall,rod(29,-61,-53,105.8,2.4))
dry('01-case',wall,(0,0,78))
dry('02-mount',lid,(0,0,116),o='-Z')
dry('03-layshaft',cyl(56,0,59.3,113.3,4),(0,0,-65),'SS304','silver',note='8 x 54')
for i,a in enumerate([59,104]):
 dry('04-'+str(i),ring(56,0,a,a+7,11,4),(0,0,[-30,90][i]),'608ZZ','silver',note='8 x 22 x 7')
 b=66.15 if not i else 102.15
 dry('05-'+str(i),ring(56,0,b,b+1.7,5.6,4.1),(0,0,[-14,71][i]),'PA6','gold')
finish('drive')
