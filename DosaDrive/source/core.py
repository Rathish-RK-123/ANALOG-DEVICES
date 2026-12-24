from math import *
from pathlib import Path
import os,sys,json,csv
from OCP.gp import gp_Ax2,gp_Pnt,gp_Dir,gp_Vec,gp_Trsf,gp_Ax1
from OCP.BRepPrimAPI import BRepPrimAPI_MakeCylinder as CY,BRepPrimAPI_MakeBox as BX,BRepPrimAPI_MakePrism
from OCP.BRepBuilderAPI import BRepBuilderAPI_MakePolygon,BRepBuilderAPI_MakeFace,BRepBuilderAPI_Transform
from OCP.BRepAlgoAPI import BRepAlgoAPI_Fuse,BRepAlgoAPI_Cut
from OCP.BRepOffsetAPI import BRepOffsetAPI_ThruSections
from OCP.BRepCheck import BRepCheck_Analyzer
from OCP.BRepTools import BRepTools
from OCP.BRep import BRep_Builder
from OCP.TopoDS import TopoDS_Shape
from OCP.TopExp import TopExp_Explorer
from OCP.TopAbs import TopAbs_SOLID
from OCP.StlAPI import StlAPI_Writer
from OCP.BRepMesh import BRepMesh_IncrementalMesh
import numpy as np
import trimesh as tm
temp=Path(os.getenv('DOSATMP','/tmp/dosawork'))
temp.mkdir(exist_ok=True)
P=gp_Pnt
def cyl(x,y,a,b,r,d=(0,0,1)):return CY(gp_Ax2(P(x,y,a),gp_Dir(*d)),r,b-a).Shape()
def rod(x,a,b,z,r):return CY(gp_Ax2(P(x,a,z),gp_Dir(0,1,0)),r,b-a).Shape()
def box(x,y,z,X,Y,Z):return BX(P(x,y,z),X-x,Y-y,Z-z).Shape()
def combine(op,s,*others):
 for q in others:
  obj=op(s,q)
  if not obj.IsDone():raise ValueError('boolean')
  obj.SimplifyResult()
  s=obj.Shape()
 return s
def sub(*a):return combine(BRepAlgoAPI_Cut,*a)
def add(*a):return combine(BRepAlgoAPI_Fuse,*a)
def ring(x,y,a,b,r,h):return sub(cyl(x,y,a,b,r),cyl(x,y,a-1,b+1,h))
def wire(ps,z):
 w=BRepBuilderAPI_MakePolygon()
 for x,y in ps:w.Add(P(x,y,z))
 w.Close()
 return w.Wire()
def poly(ps,a,b):return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(wire(ps,a)).Face(),gp_Vec(0,0,b-a)).Shape()
def xy(r,t,x=0,y=0):return x+r*cos(radians(t)),y+r*sin(radians(t))
def hexp(x,y,a,b,af,angle=0):return poly([xy(af/sqrt(3),angle+i*60,x,y) for i in range(6)],a,b)
def spin(s,x=0,y=0,deg=0,z=0,ax=(0,0,1)):
 t=gp_Trsf(); t.SetRotation(gp_Ax1(P(x,y,z),gp_Dir(*ax)),radians(deg));return BRepBuilderAPI_Transform(s,t,True).Shape()
def move(s,x,y,z):
 t=gp_Trsf();t.SetTranslation(gp_Vec(x,y,z));return BRepBuilderAPI_Transform(s,t,True).Shape()
def read(name):
 s=TopoDS_Shape();BRepTools.Read_s(s,str(temp/(name+'.brep')),BRep_Builder());return s
parts=[]
def save(name,s,group,material,color='silver',explode=(0,0,0),orient='Z',note=''):
 print(name,flush=True)
 exp=TopExp_Explorer(s,TopAbs_SOLID);n=0
 while exp.More():n+=1;exp.Next()
 assert n==1 and BRepCheck_Analyzer(s).IsValid(),(name,n)
 BRepTools.Write_s(s,str(temp/(name+'.brep')))
 BRepMesh_IncrementalMesh(s,.018,False,.09,True)
 stl=temp/(name+'.stl');w=StlAPI_Writer();w.ASCIIMode=False;w.Write(s,str(stl))
 m=tm.load(stl)
 if not m.is_volume:
  print(name,'mesh issue',m.is_watertight,m.euler_number,flush=True)
  m.update_faces(m.nondegenerate_faces(height=1e-7));m.remove_unreferenced_vertices()
  if not m.is_volume:tm.repair.fix_normals(m)
  assert m.is_volume,name
  m.export(stl)
 printable=material in ('PETG','PA6')
 parts.append(dict(name=name,group=group,stock=material,color=color,explode=explode,orient=orient if printable else '',note=note,volume=round(m.volume,2),faces=len(m.faces)))
 if printable:
  folder=Path('STL')/group;folder.mkdir(exist_ok=True)
  if orient!='Z':
   axis,angle={'-Z':([1,0,0],180),'Y':([1,0,0],90),'-Y':([1,0,0],-90)}[orient]
   m.apply_transform(tm.transformations.rotation_matrix(radians(angle),axis))
  m.apply_translation(-m.bounds[0]);m.export(folder/(name+'.stl'))
def finish(n): (temp/(n+'.json')).write_text(json.dumps(parts,indent=1))
def screw(x,y,z,d,l,reverse=False):
 r,h={3:(2.75,3),4:(3.5,4),6:(5,6)}[d]
 s=add(cyl(x,y,z,z+l,d/2),cyl(x,y,z-h,z,r))
 s=sub(s,hexp(x,y,z-h-1,z-h*.43,{3:2.5,4:3,6:5}[d]))
 return spin(s,x,y,180,z,(1,0,0)) if reverse else s
def nut(x,y,z,d,allow=0):
 af,h={3:(5.5,2.4),4:(7,3.2),6:(10,5)}[d]
 s=hexp(x,y,z-h/2-allow,z+h/2+allow,af+2*allow,30)
 return s if allow else sub(s,cyl(x,y,z-h,z+h,d/2))
def lock(s,x,z,d,l,flat,mid,opening,group,idx):
 def turn(q):return spin(q,x,mid,-90,z,(1,0,0))
 n=turn(nut(x,mid,z,d));p=turn(nut(x,mid,z,d,.16))
 # Straight axial nut chute, 2 vertical flats
 a=(5.5 if d==3 else 7)/2+.18;h=(1.2 if d==3 else 1.6)+.18
 slot=box(x-a,mid-h,min(z,opening),x+a,mid+h,max(z,opening))
 s=sub(s,rod(x,0,17,z,d/2+.18),p,slot)
 sets=sub(rod(x,flat,flat+l,z,d/2),turn(hexp(x,mid,z+flat+l-mid-1.4,z+flat+l-mid+1,1.5 if d==3 else 2)))
 save(idx+'-grub',sets,group,'SS','dark',(0,36,0),note=f'M{d} x {l} cup-free flat point')
 save(idx+'-nut',n,group,'SS','silver',(0,0,18 if opening>z else -18),note=f'M{d} hex')
 return s
