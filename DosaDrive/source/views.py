from render import *
from explode import offset
for d in items:d['explode']=offset(d)
for g,a,b in [('R',55,-25),('H',60,-24),('G',62,-22)]:
 make(g+'X',lambda n:n[0]==g,a,b,1)
make('gearX',lambda n:n.startswith(('G1','G4','G03','G04','G05')),125,-21,1)
