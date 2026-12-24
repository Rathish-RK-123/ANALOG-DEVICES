from core import *
from OCP.STEPCAFControl import STEPCAFControl_Writer
from OCP.TDocStd import TDocStd_Document
from OCP.TCollection import TCollection_ExtendedString as Str
from OCP.TDataStd import TDataStd_Name
from OCP.XCAFDoc import XCAFDoc_DocumentTool as Doc,XCAFDoc_ColorType
from OCP.Quantity import Quantity_Color,Quantity_TOC_RGB
from OCP.TopLoc import TopLoc_Location
from OCP.STEPControl import STEPControl_AsIs
items=sorted(sum([json.loads((temp/(j+'.json')).read_text()) for j in ['rotor','plates','jaws4.0','drive','gear14','gear15','gear42','gear45']],[]),key=lambda d:d['name'])
colors=dict(navy='344c66',teal='13a394',silver='c2cfdb',dark='495461',gold='eeb04b',coral='eb7547')
groups=sorted(set(d['group'] for d in items))
def step(g,exploded=False):
 doc=TDocStd_Document(Str('BinXCAF'))
 st=Doc.ShapeTool_s(doc.Main());ct=Doc.ColorTool_s(doc.Main())
 def root(n):
  p=st.NewShape();TDataStd_Name.Set_s(p,Str(n));return p
 top=root(g)
 for k in groups:
  if g!=k and g!='00_DosaDrive':continue
  parent=root(k) if g!=k else top
  for d in items:
   if d['group']!=k:continue
   n=d['name']; s=read(n)
   l=st.AddShape(s,False);TDataStd_Name.Set_s(l,Str(n))
   color=Quantity_Color(*[(v/255)**2.2 for v in bytes.fromhex(colors[d['color']])],Quantity_TOC_RGB)
   ct.SetColor(l,color,XCAFDoc_ColorType.XCAFDoc_ColorGen)
   tr=gp_Trsf()
   if exploded:tr.SetTranslation(gp_Vec(*d['explode']))
   occ=st.AddComponent(parent,l,TopLoc_Location(tr));TDataStd_Name.Set_s(occ,Str(n))
  if g!=k:st.AddComponent(top,parent,TopLoc_Location())
 st.UpdateAssemblies();w=STEPCAFControl_Writer();w.Transfer(doc,STEPControl_AsIs);print(w.Write(('Exploded/' if exploded else 'STEP/')+g+'.step'))
if __name__=='__main__':
 with open('BOM.csv','w') as f:
  rows=csv.DictWriter(f,['group','name','stock','orient','note','volume','faces'],extrasaction='ignore');rows.writeheader();rows.writerows(items)
 for g in groups+['00_DosaDrive']:step(g)
