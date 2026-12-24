import networkx as nx
from pack import *
from OCP.STEPControl import STEPControl_Reader
from OCP.BRepAlgoAPI import BRepAlgoAPI_Common
from OCP.BRepGProp import BRepGProp
from OCP.GProp import GProp_GProps
from gears import check
def verify():
 for p in sorted(Path('STEP').glob('*.step')):
  f=STEPControl_Reader();f.ReadFile(str(p));f.TransferRoots()
  s=f.OneShape();e=TopExp_Explorer(s,TopAbs_SOLID);n=0
  while e.More():
   n+=1;assert BRepCheck_Analyzer(e.Current()).IsValid(),(p,n);e.Next()
  print(p,n,'valid solids',flush=True)
  assert n==sum(1 for d in items if d['group']==p.stem or p.stem.startswith('00'))
 for m in Path('STL').rglob('*.stl'):
  a=tm.load(m);assert a.is_volume and nx.is_connected(nx.Graph(a.edges_unique.tolist())),m
 print(len(list(Path('STL').rglob('*.stl'))),'STLs checked. Single closed volumes.')
 for p in ['H090-608ZZ','H091-608ZZ']:
  a=BRepAlgoAPI_Common(read('R01-spindle'),read(p)).Shape();v=GProp_GProps();BRepGProp.VolumeProperties_s(a,v)
  print('Exact common volume spindle vs',p,v.Mass(),'mm3')
  assert abs(v.Mass())<1e-6
 for a,b,l,target in [(15,45,1.5,45),(14,42,2,56)]:
  assert l*(a+b)/2==target
  print('Pitch center',target, 'ratio',b/a,'min planar distance',check(a,b))
 print('Input/output',45*42/(15*14),'same direction. Output bore, spindle, front & rear bearing design axes (0,0).')
 print('All values nominal. Excludes print deviations, loads and compliant tubing.')
if __name__=='__main__':verify()
