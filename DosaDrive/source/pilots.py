from housing import *
# Cold print before brass insertion. STEP describes installed inserts.
s=read('H02-bulkhead')
holes=bolts+[(77+dy*sin(radians(7.5)),k*((48-77*sin(radians(7.5)))/cos(radians(7.5))+dy*cos(radians(7.5)))) for dy in (-14,14) for k in (1,-1)]
for x,y in holes:
 s=add(s,ring(x,y,58,66,3.15,2.65)) if (x,y) not in bolts else add(s,ring(x,y,59.8,66,3.15,2.65))
assert BRepCheck_Analyzer(s).IsValid()
BRepMesh_IncrementalMesh(s,.018,False,.09,True)
stl=temp/'cold.stl';w=StlAPI_Writer();w.ASCIIMode=False;w.Write(s,str(stl))
m=tm.load(stl);assert m.is_volume
m.apply_transform(tm.transformations.rotation_matrix(pi,[1,0,0]));m.apply_translation(-m.bounds[0]);m.export('STL/01_Head/H02-bulkhead.stl')
