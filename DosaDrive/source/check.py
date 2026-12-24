from pack import *
import manifold3d as md
def loadm(n):return tm.load(temp/(n+'.stl'))
mesh={d['name']:loadm(d['name']) for d in items}
def solid(m):return md.Manifold(md.Mesh(m.vertices.astype('float32'),m.faces.astype('uint32')))
sol={n:solid(m) for n,m in mesh.items()}
assert all(v.status()==md.Error.NoError for v in sol.values())
def screen(a,b):
 x,y=a.bounding_box(),b.bounding_box()
 return all(min(x[i+3],y[i+3])-max(x[i],y[i])>1e-5 for i in range(3))
def collision(a,b):
 if not screen(a,b):return 0
 return (a^b).volume()
log=[]
def out(*a):log.append(' '.join(map(str,a)));print(*a,flush=True)
out(len(items),'instances')
for i,(n,a) in enumerate(sol.items()):
 for k,b in list(sol.items())[:i]:
  vol=collision(a,b)
  if vol>.001:out(n,k,round(vol,5))
for deg in range(0,51,2):
 bad=[]
 for h,sgn in [('U',1),('L',-1)]:
  n='H03'+h+'-track-4.0'
  a=sol[n].translate((76,0,0)).rotate((0,0,sgn*deg)).translate((-76,0,0))
  for k,b in sol.items():
   if k.startswith(('H03','H05','H041','H042')):continue
   v=collision(a,b)
   if v>.02:bad.append((k,round(v,3)))
 out('Open',deg,bad)
Path('checks/clearances.txt').write_text('\n'.join(log))
