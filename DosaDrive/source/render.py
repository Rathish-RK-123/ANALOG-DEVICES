from pack import *
from PIL import Image
import ctypes,subprocess
subprocess.run(['g++','-O3','-fPIC','-shared','source/shade.cpp','-o',str(temp/'shade.so')],check=True)
fn=ctypes.CDLL(str(temp/'shade.so')).render
fn.restype=None
mesh={d['name']:tm.load(temp/(d['name']+'.stl')) for d in items}
def make(name,filter,a=35,b=23,expl=0,sz=2150):
 a,b=radians(a),radians(b)
 matrix=np.array([[cos(a),0,sin(a)],[sin(a)*sin(b),-cos(b),-cos(a)*sin(b)],[sin(a)*cos(b),sin(b),-cos(a)*cos(b)]])
 tris=[]
 for i,d in enumerate(items):
  n=d['name']
  if not filter(n):continue
  pts=(mesh[n].triangles+np.array(d['explode'])*expl)@matrix.T
  row=[*bytes.fromhex(colors[d['color']]),i];tris.append(np.column_stack([pts.reshape(-1,9),np.tile(row,(len(pts),1))]))
 t=np.vstack(tris).astype('f');p=t[:,:9].reshape(-1,3);mi=p.min(0);diff=p.max(0)-mi;s=sz/max(diff[:2])
 t[:,:9]=((p-mi)*s+8).reshape(-1,9);w,h=(np.ceil(diff[:2]*s)+17).astype(int)
 pixels=np.zeros((h,w,4),dtype=np.uint8)
 fn(int(w),int(h),len(t),ctypes.c_void_p(t.ctypes.data),ctypes.c_void_p(pixels.ctypes.data))
 im=Image.fromarray(pixels);im.save(temp/(name+'.png'));im.thumbnail((550,425));im.save(temp/(name+'S.png'))
if __name__=='__main__':
 make('assembly',lambda n:True,-34,-23)
 make('inside',lambda n:n[0]!='G' and not n.startswith(('H01','H04','H09')),0,0)
 for i,g in enumerate('HRG'):
  for tag,a,b in [('F',0,0),('S',90,0),('T',0,90),('X',60,-24)]:
   make(g+tag,lambda n:n[0]==g,a,b,1 if tag=='X' else 0)
 make('train',lambda n:n.startswith(('G1','G4','G03','G04','G05','R01')),158,-23)
 make('gearX',lambda n:n.startswith(('G1','G4','G03','G04','G05')),125,-21,1)
 for i in [15,45,14,42]:
  for suf,a in [('F',0),('S',90)]:make(str(i)+suf,lambda n:n.startswith('G'+str(i)+'-h'),a,0,sz=1024)
