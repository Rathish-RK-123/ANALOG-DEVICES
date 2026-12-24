from pack import *
def offset(d):
 n=d['name'];x,y,z=d['explode']
 if n[:2] in ['RA','RB']:
  f=-1 if n[1]=='A' else 1
  x=f*27;y=f*22
  if 'shim' in n:z*=1.14
  elif 'pin' in n:z=-115
  else:z*=1.3
 elif n.startswith(('R02','R03','R04','R05','R09','R10')):z*=1.25
 elif n.startswith('R01'):y=-25
 elif n.startswith(('R07','R08')):
  if 'nut' in n:y=18;z*=1.5
  else:y=54;z=12 if n[2]=='8' else -12
 if n[0]=='G':
  if n.startswith('G01'):z=129
  elif n.startswith('G02'):z=207
  elif n.startswith('G50'):z=250
  elif n.startswith('G70'):z=183
  elif n.startswith('G42'):x=-40;z=-22
  elif n.startswith('G15'):x=-12;y-=55;z=62
  elif n.startswith('G60'):z=-80
  elif n.startswith('G04-1'):z=97
  if 'nut' in n:z+=19
  if 'grub' in n:y+=30
 if n[0]=='H':
  if n.startswith('H06'):x=52
  if n.startswith(('H07','H08')):x=52
  if n.startswith('H07'):z=39
  if n.startswith('H03'):y*=1.6
  if n.startswith('H05'):y*=1.6
 return x,y,z
if __name__=='__main__':
 for d in items:d['explode']=offset(d)
 import pack
 for g in groups:step(g,True)
