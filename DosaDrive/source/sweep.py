from pack import *
import manifold3d as md
def solid(name):
 m=tm.load(temp/(name+'.stl'))
 return md.Manifold(md.Mesh(m.vertices.astype('float32'),m.faces.astype('uint32')))
def turn(a,x,y,angle):
 return a.translate((-x,-y,0)).rotate((0,0,angle)).translate((x,y,0))
for i,j,x,y,X,Y in [(15,45,29,-36,56,0),(14,42,56,0,0,0)]:
 a,b=(solid('G%d-herringbone'%k) for k in [i,j])
 volumes=[(turn(a,x,y,t*360/i)^turn(b,X,Y,-t*360/j)).volume() for t in np.linspace(0,1,25)]
 print(i,j,'25 full-face mesh positions. Max overlap mm3',max(volumes),flush=True)
 assert max(volumes)<1e-6
# Rigid roller track radial extremes in channel and lips
for gap in (2.2,3.0,3.5,4.0,4.5,5.0,5.5):
 for suffix in 'UL':
  a=solid('H03'+suffix+'-track-'+str(gap))
  for z,r in [(33,51.5+gap),(19.5,51.5+gap-1.6)]:
   b=md.Manifold.cylinder(2,r-.025,quality=720).translate((0,0,z-1))
   if z==33:
    for sign in [1,-1]:
     cut=md.Manifold.cube((42,r-.025,2)).translate((0,0 if sign>0 else -r+.025,32)).rotate((0,0,-7.5*sign))
     assert (a^cut).volume()<.0001,(gap,suffix,z,'tangent')
   assert (a^b).volume()<.0001,(gap,suffix,z)
 print('Gap',gap,'both halves clear radial sweep and tangent. Minimum nominal lip margin',round(gap-1.6,2),flush=True)
