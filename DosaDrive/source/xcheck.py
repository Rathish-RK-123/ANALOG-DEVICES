from explode import *
import manifold3d as md
from OCP.STEPControl import STEPControl_Reader
for g in groups:
 parts={}
 for d in items:
  if d['group']!=g:continue
  n=d['name'];m=tm.load(temp/(n+'.stl'))
  a=md.Manifold(md.Mesh(m.vertices.astype('float32'),m.faces.astype('uint32'))).translate(offset(d))
  for k,b in parts.items():
   v=(a^b).volume()
   if v>.01:print(n,k,v,flush=True)
  parts[n]=a
 f=STEPControl_Reader();f.ReadFile('Exploded/'+g+'.step');f.TransferRoots()
 e=TopExp_Explorer(f.OneShape(),TopAbs_SOLID);n=0
 while e.More():
  n+=1;assert BRepCheck_Analyzer(e.Current()).IsValid();e.Next()
 assert n==len(parts)
 print(g,n,'valid exploded solids',flush=True)
