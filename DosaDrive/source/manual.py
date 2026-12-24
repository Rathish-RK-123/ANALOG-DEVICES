import os,math
from pathlib import Path
from reportlab.pdfgen import canvas
from reportlab.pdfbase import pdfmetrics as pm
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.lib.colors import HexColor
from reportlab.lib.utils import simpleSplit
from PIL import Image
T=Path(os.getenv('DOSATMP','/tmp/dosawork'))
for n,f in [('R','Sans'),('B','Sans-Bold'),('M','SansMono')]:pm.registerFont(TTFont(n,'/usr/share/fonts/truetype/dejavu/DejaVu'+f+'.ttf'))
c=canvas.Canvas('Workshop.pdf',pagesize=(1200,840));c.setTitle('DosaDrive  |  Workshop drawings and build sequence')
ink='#172F44';mute='#415d70';accent='#00796f';warm='#b84d26';pale='#edf4f5';line='#b9cdd0';white='#ffffff';num=0
def txt(x,y,s,size=14,f='R',col=ink,align='l'):
 c.setFont(f,size);c.setFillColor(HexColor(col))
 w=pm.stringWidth(s,f,size)
 if align=='c':x-=w/2
 if align=='r':x-=w
 if x+w>1190 or x<5:print('bounds',num,s)
 c.drawString(x,840-y,s)
def ln(x,y,u,v,col=line,w=1):
 c.setStrokeColor(HexColor(col));c.setLineWidth(w);c.line(x,840-y,u,840-v)
def rect(x,y,w,h,bg=pale,edge=None):
 c.setFillColor(HexColor(bg));c.setStrokeColor(HexColor(edge or bg));c.rect(x,840-y-h,w,h,fill=1,stroke=bool(edge))
def circ(x,y,r,col=accent,w=1.3,bg=None):
 c.setStrokeColor(HexColor(col));c.setLineWidth(w);c.setFillColor(HexColor(bg or white));c.circle(x,840-y,r,stroke=1,fill=bool(bg))
def para(x,y,w,s,size=15,f='R',col=mute):
 for row in simpleSplit(s,f,size,w):
  txt(x,y,row,size,f,col);y+=size*1.45
 return y
def step(x,y,w,k,title,s):
 txt(x,y,k,15,'M',warm);txt(x+38,y,title,16,'B')
 return para(x+38,y+24,w-38,s,13.8)+13
def pic(n,x,y,w,h):
 p=str(T/(n+'.png'));a,b=Image.open(p).size;sc=min(w/a,h/b);a*=sc;b*=sc;x+=(w-a)/2;y+=(h-b)/2
 c.drawImage(p,x,840-y-b,a,b,mask='auto');return x,y,a,b
def page(title,cat):
 global num
 if num:c.showPage()
 num+=1;rect(0,0,1200,6,accent)
 txt(46,42,'DOSA DRIVE     /     '+cat.upper(),13,'B',accent)
 txt(1154,42,'DD–01    /    REV A    /    PROTOTYPE',13,'M',mute,'r')
 txt(44,90,title,32,'B');ln(46,111,1154,111)
 ln(46,793,1154,793);txt(46,818,'DIMENSIONS IN mm     /     DO NOT SCALE     /     +Z FROM BRIDGE TO MOTOR',11,'M',mute)
 txt(1154,818,'WORKSHOP SERIES      '+str(num).zfill(2),12,'B',accent,'r')
def label(x,y,s):txt(x,y,s,13,'B',accent)
def dim(x,y,u,v,s,offset=0):
 d=math.hypot(u-x,v-y);a=math.atan2(v-y,u-x);nx=-math.sin(a);ny=math.cos(a)
 if offset:
  for X,Y in [(x,y),(u,v)]:ln(X,Y,X+nx*offset,Y+ny*offset,mute,.7)
 x+=nx*offset;y+=ny*offset;u+=nx*offset;v+=ny*offset
 ln(x,y,u,v,accent,1)
 for X,Y,sg in [(x,y,1),(u,v,-1)]:
  for sign in [1,-1]:ln(X,Y,X+sg*6*ny+sign*nx*2,Y-sg*6*nx+sign*ny*2,accent,1)
 c.saveState();c.translate((x+u)/2,840-(y+v)/2);c.rotate(-math.degrees(a) if abs(a)<1.56 else 90)
 w=pm.stringWidth(s,'B',13)+8
 c.setFillColor(HexColor(white));c.rect(-w/2,-8,w,17,stroke=0,fill=1)
 c.setFillColor(HexColor(accent));c.setFont('B',13);c.drawCentredString(0,-4,s);c.restoreState()
def table(x,y,ws,head,rows,h=33,fs=13):
 for i,row in enumerate([head]+rows):
  rect(x,y,sum(ws),h,ink if not i else (pale if i%2 else white));xx=x
  for j,(cell,w) in enumerate(zip(row,ws)):
   f='B' if j==0 or i==0 else 'R'
   if pm.stringWidth(cell,f,fs)>w-15:print('wide',num,cell,w)
   txt(xx+9,y+h/2+fs*.34,cell,fs,f,white if not i else ink);xx+=w
  y+=h
 return y
page('Two-roller peristaltic pump','Assembly overview')
pic('assembly',50,146,560,557)
txt(646,170,'10 × 15 tube    /    9:1 reduction',24,'B')
para(648,210,482,'The upper port feeds a single tube around the left side of the rotor to the lower port. Only the tube carries batter. The shaft runs straight through the rear plate into a D-bore output gear.',16)
table(648,326,[137,352],['Sheets','Build sequence'],[['02 – 04','Head, hinged jaws and tube routing'],['05 – 06','Roller cassette and shaft lock'],['07 – 10','Transmission, motor mount and mesh'],['11 – 12','Turned parts and hardware'],['13 – 14','Printing, setup and verification']],36,14)
label(648,591,'DESIGN STATUS')
para(648,619,489,'Geometry checked in CAD. No physical build, torque test, food-contact qualification or leak test has been performed. Prove closure with water before dosing. The rear plate is a partition with a shaft opening, not a liquid seal.',15)
label(49,751,'FRONT   /   ASSEMBLY AS SUPPLIED')
txt(648,751,'189.7 × 151.4 × 118 body envelope, excluding motor and projecting M3 tips.',12.3,'R',mute)
def ortho(key,title,wh,depth,notes):
 page(title,'01   /   Head' if key=='H' else '03   /   Transmission')
 label(53,145,'FRONT     /     XY');x,y,w,h=pic(key+'F',85,180,510,420)
 dim(x,y,x+w,y,wh[0],-18);dim(x,y,x,y+h,wh[1],22)
 label(660,145,'RIGHT     /     ZY');X,Y,W,H=pic(key+'S',650,183,235,396)
 dim(X,Y,X+W,Y,depth,-21)
 label(960,145,'TOP     /     XZ');a,b,p,q=pic(key+'T',915,189,232,130)
 dim(a,b+q,a+p,b+q,wh[0],19)
 for i,(tag,st) in enumerate(notes):
  label(60+370*i,652,tag);para(60+370*i,679,333,st,14)
 return x,y,w,h
x,y,w,h=ortho('H','Bearing bridge and rear bulkhead',('189.7','151.4'),'66',[
 ('BEARING SEATS','Two Ø22.04 × 7 seats at (0, 0), with Ø17.4 relief. The extra blind seat at (56, 0) carries the dry layshaft. Front and rear webs are 8 thick.'),
 ('CHAMBER','Bridge Z0–8, bulkhead Z58–66. Clear depth 50. Track Z18–48. The two 3 mm guide lips leave a 24 mm channel at Z21–45.'),
 ('RETENTION','M6 hinge at (−76, 0). Latches at (13, ±65). Clamp centres (77, ±38.28) approximately. Two Ø4.5 holes per clamp on 28 pitch.')])
xx=x+w*86.7/189.7;yy=y+h/2
dim(x+10.7*w/189.7,yy,xx,yy,'76',-48)
dim(xx+13*w/189.7,yy-65*h/151.4,xx+13*w/189.7,yy+65*h/151.4,'130',-76)
label(917,390,'LOCATION DATUM')
para(917,417,224,'Origin at the main shaft. X points toward the ports. Y points up. The right and top views share the front view’s Z datum.',14)
page('Tube route and occlusion settings','01   /   Track geometry')
x=303;y=433;s=3.18
def pt(r,a):return x+s*r*math.cos(math.radians(a)),y-s*r*math.sin(math.radians(a))
def arc(r,a,b,col,w):
 c.setStrokeColor(HexColor(col));c.setLineWidth(w)
 c.arc(x-r*s,840-y-r*s,x+r*s,840-y+r*s,a,b-a)
circ(x,y,51.5*s,line,1);circ(x,y,40.5*s,mute,1)
for sig in (1,-1):
 circ(x+sig*40.5*s,y,11*s,ink,1.5,pale);circ(x+sig*40.5*s,y,4*s,ink,1,white)
 t=82.5*sig
 for r,col,W in [(48,'#f5c3a7',15*s),(48,warm,1.5)]:
  u,v=pt(r,t);ln(u,v,x+s*94,y-s*sig*(r-94*math.sin(math.radians(7.5)))/math.cos(math.radians(7.5)),col,W)
 ln(*pt(55.5,t),*pt(55.5/math.cos(math.radians(15)),67.5*sig),accent,4)
 ln(*pt(56,t),*pt(75,t),mute,1);ln(*pt(59,67.5*sig),*pt(75,67.5*sig),mute,1)
 arc(71,67.5*sig,t,ink,1.2)
 txt(*pt(82,75*sig),'15°',14,'B',ink,'c')
 txt(x+78*s,y-s*sig*38.27-5,'IN' if sig==1 else 'OUT',13,'B',ink,'c')
arc(48,82.5,277.5,'#f5c3a7',15*s)
arc(48,82.5,277.5,warm,1.7);arc(55.5,82.5,277.5,accent,4);arc(66,67.5,292.5,ink,1.5)
circ(x,y,4*s,ink,1,white);dim(x,y,x+40.5*s,y,'40.5',43)
ln(*pt(55.5,138),157,213,accent);txt(48,202,'R55.5  /  195°',15,'B',accent)
ln(*pt(66,220),138,653);txt(47,675,'Ø132 arc body',15,'B')
label(54,743,'FREE TUBE PATH    /    SECTION AT Z33')
txt(54,768,'Orange shows the undeformed tube through the roller envelope.',13,'R',mute)
label(660,149,'NOMINAL GEOMETRY')
para(660,178,485,'Track radius 55.5 less 40.5 pin radius and 11 roller radius gives 4.0. The 5.0 double wall then has 1.0 geometric squeeze. This predicts contact. Actual sealing depends on tubing and compliance.',15)
table(660,289,[162,151,173],['Gap pair','Track radius','Use'],[['5.5 / 5.0','57 / 56.5','Load or trial'],['4.5 / 4.0','56 / 55.5','Tune reference'],['3.5 / 3.0','55 / 54.5','Thinner walls'],['2.2','53.7','Minimum gap']],33)
label(660,493,'SETTING THE TWO HALVES')
para(660,523,485,'Use equal H03U and H03L sizes. The two M6 bolts lock Ø13 sleeves with bores offset 1 mm toward −X at neutral. Re-index each sleeve slightly with the bridge off to trim alignment. Gauge both halves again. The full range requires changing jaw pairs.',14.5)
para(660,658,485,'The constant-radius surfaces meet across a 0.20 split. Each tangent ramp adds about 1.96 radial clearance at 15°. Continue along the 7.5° inclined tube axes to the split Ø14.2 collars. Ease the edges by hand.',14.5)
page('Clamshell assembly and tube service','01   /   Exploded assembly')
pic('HX',40,148,610,480)
label(55,668,'FROM THE FRONT')
para(55,697,555,'H01 bridge  →  H03 jaws and H05 sleeves  →  H02 bulkhead. Orange caps face the operator. Fit the brass inserts before installing the bearings and the dry enclosure.',14.5)
y=158
for i,(title,body) in enumerate([
 ('Prepare the frame','Fit ten M4 inserts per sheet 13. Seat both main 608ZZ units from the outside faces. The layshaft pocket opens to the dry side. Support the shoulder while fitting.'),
 ('Install the rotor from sheet 06','Slide the rear thrust ring and rotor shaft into the rear bearing. Keep the output flat facing +Y. Add the front ring. Slide the bridge over the shaft.'),
 ('Join the two jaws','Place the upper knuckle toward the front. Fit the M6 × 55 pivot and a washer at each end. Seat the rear nut in its hex pocket. Check for free motion without side play.'),
 ('Route one continuous hose','Park the rollers horizontally. Feed from upper right under the bridge, around the left roller and back out below. Close both jaws, fitting the eccentric sleeves and M6 × 50 locks.'),
 ('Set both clamps','Install each H06 base and cap with two M4 × 45 screws. Tighten evenly to about 1 mm split, checking bore flow and pull resistance. Leave both ends reachable.'),
 ('Remove for cleaning','Disconnect power and relieve pressure. Remove the caps and latch screws. Support the bridge, swing both jaws apart and draw a free end through. Catch loose sleeves, washers and nuts.')]):
 y=step(676,y,477,f'{i+1:02}',title,body)
print('end',num,y)
page('Rotor pitch and running clearances','02   /   Rotor')
label(62,150,'FRONT     /     180° OPPOSED')
x,y,w,h=pic('RF',62,207,516,162);dim(x,y,x+w,y,'103 across rollers',-27)
dim(x+w*11/103,y+h*.5,x+w*92/103,y+h*.5,'81 pin centres',h*.5+28)
label(62,450,'RIGHT     /     SHAFT AXIS')
x,y,w,h=pic('RS',62,496,516,174);dim(x,y,x+w,y,'98',-23)
dim(x+w*18.5/98,y+h,x+w*47.5/98,y+h,'29',22)
label(674,150,'TOP     /     AXIAL STACK')
x,y,w,h=pic('RT',691,185,421,399)
dim(x,y+h*13.5/98,x,y+h*52.5/98,'39',22)
dim(x+w,y+h*9/98,x+w,y+h*57/98,'48',-21)
table(657,615,[143,165,183],['Element','Z interval','Fit'],[['R02 / R03','13.5–18.5 / 47.5–52.5','5 each, plus bosses'],['Shims','18.5–19 / 47–47.5','Inner ring contact'],['Bearing train','19–47','4 × 7 per side'],['R04 / R05','7.25–13.5 / 52.5–58.75','0.25 end gap each']],30,12)
para(60,732,530,'Ø8.02 blind pin sockets terminate at Z8.9 and 57.1. Boss ends at Z8.3 and 57.7 leave 0.30 to the plates. Check this clearance over a full turn.',14)
page('Build the bearing cassette','02   /   Exploded assembly')
pic('RX',48,125,1098,365)
ln(48,511,1152,511)
for X,k,title,body in [
 (49,'01','Load the two pins','Lay R02 bosses down. Slip an Ø8 × 48 pin into each socket. Stack one 0.5 shim, four 608ZZ bearings and one more shim per pin. Each shim bears only on the inner race.'),
 (425,'02','Fit the centre lock','Load the opposite ends of R06 with M4 nuts and start both M4 × 10 screws. Align the +Y screw line with the shaft flat. Place R03 on the two pins and seat the hub between the cheeks.'),
 (802,'03','Clamp and inspect','Run two M4 ties through at X ±21. Trim to 43 under head. Fit rear nuts evenly. Check every outer race by hand. If one drags, measure the actual bearing stack and select thinner shims.')]:
 step(X,551,349,k,title,body)
rect(50,715,1100,60)
para(64,738,1070,'Slide R01 to put its front end 13.5 ahead of the front cheek web. Tighten both hub screws onto the 1 mm flat. Add R04 and R05 outside the cheeks. Reverse this sequence for bearing replacement. Never pull the stack together against a trapped outer race.',13.4)
x,y,w,h=ortho('G','Gear case and NEMA 17 interface',('156','114'),'62',[
 ('DRY CASE','Wall Z66–110. Cover Z110–118. Rear tips reach Z122 and mounting inserts start at Z60. Six M4 × 50 screws seat in counterbores at Z112.'),
 ('MOTOR FACE','Centre (29, −36). Four Ø3.44 holes on a 31 square. Through register Ø22.6. Allow 4 mm thread engagement. Assume a 24 projection and a flat 2 from the shaft centre. Check your motor.'),
 ('INTERMEDIATE SUPPORT','Ø22.04 seats at (56, 0) in H02 and G02. Inner races at Z59–66 and 104–111. Two Ø11.2 × Ø8.2 spacers, each 1.7 thick.')])
dim(x+54*w/156,y+54*h/114,x+110*w/156,y+54*h/114,'56',-65)
label(915,394,'CASE FASTENER AXES')
para(915,423,235,'Top row Y48 at X −48, 20 and 96. Bottom row Y−54 at X −48, −2 and 96. The Ø4.8 tool port enters from −Y at X29, Z105.8.',14)
page('Herringbone gears and hub details','03   /   Tooth geometry')
for i,(n,m,p,o,b,total,note) in enumerate([(15,1.5,22.5,25.5,14,21.5,'Ø5.10 bore   /   M3 lock'),(45,1.5,67.5,70.5,14,14,'16.35 AF through hex'),(14,2,28,32,18,33.8,'Ø8 bore   /   16 AF drive'),(42,2,84,88,18,30,'Ø8.14 D bore   /   M4 lock')]):
 X=55+(i%2)*559;Y=153+(i//2)*263
 txt(X,Y,'G'+str(n)+'    /    '+str(n)+' teeth',17,'B')
 txt(X+510,Y,'m '+str(m)+'     ·     pitch Ø'+str(p),14,'M',accent,'r')
 x,y,w,h=pic(str(n)+'F',X+28,Y+22,169,159)
 dim(x,y+h,x+w,y+h,'Ø'+str(o),17)
 x,y,w,h=pic(str(n)+'S',X+210,Y+22,130,159)
 # use radial height as scale for short face widths
 dim(x,y+h,x+w*b/total,y+h,str(b),17)
 para(X+355,Y+57,161,note,14)
 para(X+355,Y+127,160,'Overall '+str(total),14,'B',accent)
 ln(X,Y+224,X+509,Y+224)
label(56,696,'PROFILE DEFINITION')
para(56,724,1085,'Transverse module and 25° transverse pressure angle. Each half twists at 25° with opposite hands meeting at mid-face. Involute flanks are sampled with 10 stations and lofted through five sections per half. Addendum 1.0 m, dedendum 1.3 m. Target total pitch backlash 0.26 for stage 1 and 0.32 for stage 2. Preserve the tooth phase when mating the hex drive.',14)
page('Shaft layout and drive path','03   /   Exploded gear train')
pic('gearX',47,136,638,420)
label(735,152,'AXES LOOKING FROM THE PUMP')
a=856;b=301;sc=2.7
for dx,dy,r1,r2 in [(0,0,42,0),(56,0,14,33.75),(29,-36,0,11.25)]:
 X=a+dx*sc;Y=b-dy*sc
 if r1:circ(X,Y,sc*r1,accent,2)
 if r2:
  c.setDash(5,3);circ(X,Y,sc*r2,warm,2);c.setDash()
 circ(X,Y,4,ink,1,ink)
dim(a,b,a+56*sc,b,'56',-47);dim(a+56*sc,b,a+29*sc,b+36*sc,'45',-30)
txt(730,479,'Stage 1   /   15 → 45',14,'B',warm);txt(944,479,'Stage 2   /   14 → 42',14,'B',accent)
para(732,508,414,'O (0, 0)     I (56, 0)     M (29, −36)',15,'M')
table(53,569,[166,236,257,191,246],['Mesh','Pitch calculation','Axis check','Speed ratio','Minimum separation'],[['G15 → G45','1.5 × (15 + 45) / 2','√(27² + 36²) = 45','45 / 15 = 3','0.119 sampled'],['G14 → G42','2 × (14 + 42) / 2','56 − 0 = 56','42 / 14 = 3','0.146 sampled']],34,14)
para(55,710,1090,'Total reduction 3 × 3 = 9. Two external meshes restore the input direction. G42 shares the rotor centreline and the same shaft. The 16 mm male hex on G14 slides through G45, allowing both gears to be printed flat. The intermediate shaft is supported at both ends.',15)
page('Install the dry transmission','03   /   Assembly order')
pic('GX',45,148,549,422)
label(50,616,'ASSEMBLE RADIALLY')
para(50,646,525,'The opposing helices prevent sliding two meshed gears axially into place. Mate each pair from the side while one member is free to move. Index the parts using the STEP assembly. Fit the case after both stages turn freely.',15)
y=154
for i,(title,body) in enumerate([
 ('Prepare the output','Load the G42 nut from the rear. Slide the D bore onto the shaft with the teeth at Z68–86. Tighten M4 × 10 against the rear flat. Fit G04-0 and the first G05 ring into the bulkhead stack.'),
 ('Mesh stage 2 from the side','Roll G14 into G42 at Z68–86. Align its bore with the lower bearing. Insert the smooth layshaft from the rear with a close sliding fit. Keep its front end about 0.3 off the pocket floor.'),
 ('Fit the compound wheel','Slip G45 over the hex to Z88–102. Add the second G05 spacer. Seat the rear 608ZZ in G02. Check that the hex drive seats without rocking or preventing the faces from lining up.'),
 ('Prepare the input','Load the M3 nut and short set screw in G15. Mate G15 radially with G45, hub to rear. Hold at Z88–102 on a temporary Ø5 pin. Lower the wall over the train. Mount the stepper to G02 with four M3 screws from inside.'),
 ('Close the case','Align the motor flat with the loose grub screw. Remove the temporary pin, then engage both shafts together. Fit six M4 × 50 screws. Turn by hand to line up the M3 screw with the tool port. Tighten against the flat.'),
 ('Verify movement','Prove smooth motion and a full nine input turns per one output turn. Recheck end float, motor pilot clearance and both meshes after tightening.')]):
 y=step(618,y,534,str(i+1).zfill(2),title,body)
print('end',num,y)
page('Stainless shafts, roller pins and shims','04   /   Metal details')
label(58,155,'R01    /    MAIN SPINDLE     ×1     /     SS304')
def bar(x,y,l,k,flat=False):
 end=x+l*k
 rect(x,y, l*k,8*k,pale,ink)
 if flat:
  for a,b in [(20,46),(66,98)]:
   rect(x+a*k,y-1,(b-a)*k+1,k+1,white);ln(x+a*k,y+k,x+b*k,y+k,ink)
   ln(x+a*k,y,x+a*k,y+k,ink);dim(x+a*k,y,x+b*k,y,str(b-a),-25)
 ln(x-9,y+4*k,end+9,y+4*k,mute,.7);dim(x,y+8*k,end,y+8*k,str(l),23)
 dim(end,y,end,y+8*k,'Ø8',-22)
bar(68,221,98,8,True)
dim(68,221,228,221,'20',-25)
circ(1020,252,54,ink,1.2,pale);rect(965,194,110,17,white);ln(984,211.5,1056,211.5,ink,1.4);dim(1056,211.5,1056,306,'7',-40)
para(69,355,1060,'Both flats face +Y. Cut to 3.00 from centre (1.00 depth) over Z20–46 and Z66–98. Control flat depth to ±0.03. Keep the journals round and deburr the transitions. The rear flat runs out at the end of the shaft.',15)
label(62,439,'RA / RB    /    PINS     ×2');bar(68,475,48,6)
label(478,439,'G03    /    LAYSHAFT     ×1');bar(485,475,54,6)
label(905,439,'RA / RB    /    SHIMS     ×4')
circ(957,513,45,ink,1.2,pale);circ(957,513,32,ink,1,white);rect(1041,468,4,90,pale,ink)
txt(1060,503,'Ø11.4',14,'B');txt(1060,526,'ID 8.1',14,'B');txt(1060,549,'t 0.50',14,'B')
table(60,602,[255,300,530],['Stock','Workshop target','Acceptance'],[['Ø8 shafts and pins','7.990–7.995, lengths ±0.05','Test on the actual 608 bores. Select a light sliding fit.'],['SS304 shim stock','0.50 ±0.02, ID / OD ±0.05','Flat and burr-free. Verify clearance to the shield.'],['Edges and ends','Break 0.15 × 45° at shaft ends','Polish edges, clean thoroughly and check for straightness.']],38,14)
page('Hardware schedule and purchase dimensions','04   /   Fasteners')
label(54,147,'SOCKET CAP     /     LENGTH UNDER HEAD')
rect(76,203,42,70,pale,ink);rect(118,219,211,38,pale,ink);ln(63,238,341,238)
dim(118,219,329,219,'L',-33);dim(329,219,329,257,'d',-22);dim(76,273,118,273,'k',21)
label(427,147,'FLAT POINT     /     FULL LENGTH')
rect(451,211,169,52,pale,ink);ln(451,222,477,222,ink);ln(477,222,477,252,ink);ln(477,252,451,252,ink)
dim(451,211,620,211,'L',-25);dim(620,211,620,263,'d',-23)
label(767,147,'STANDARD SOCKET HEAD ENVELOPES')
table(766,166,[77,81,74,66,86],['Size','Head Ø','k','Key','Pitch'],[['M3','5.5','3','2.5','0.5'],['M4','7','4','3','0.7'],['M6','10','6','5','1.0']],33)
table(52,334,[256,94,326,426],['Part references','Qty','Nominal detail','Use'],[
 ['H040 / H041 / H042','1 + 2','M6 × 55 / M6 × 50','Pivot / two adjustable latches'],
 ['H04 nuts and washers','3 + 6','10 AF × 5 / Ø10 × Ø6.4 × 1','One washer at each end, rear hex trap'],
 ['H08 / H07','4 + 4','M4 × 45 / M4 brass Ø6 × 6','Tube caps and inserts'],
 ['R09 / R10','2 + 2','M4 × 43 / 7 AF × 3.2','Cut from 45, chase thread and deburr'],
 ['R07 / R08 / G42','3 + 3','M4 × 10 flat / 7 AF × 3.2','Shaft locks and matching captive nuts'],
 ['G15','1 + 1','M3 × 6 flat / 5.5 AF × 2.4','Motor lock and captive nut'],
 ['G50 / G60','6 + 6','M4 × 50 / M4 brass Ø6 × 6','Rear case screws and inserts'],
 ['G70','4','M3 × 12','Motor face, verify tapped depth first'],
 ['608ZZ','12','Ø8 × Ø22 × 7','8 roller + 2 main + 2 intermediate']],36,14)
para(54,729,1090,'Use stainless fasteners. Threads, race internals and knurling are represented by smooth envelopes. Use a smooth pivot shank at the hinge and enough thread for the recessed nut. Check grip lengths on purchased hardware.',14)
page('Print plan and fit checks','05   /   Fabrication')
label(52,149,'0.4 mm NOZZLE    /    0.20 mm LAYERS    /    GEARS AT 0.12–0.16 mm')
table(52,173,[272,142,190,497],['STL family','Polymer','Walls / infill','Orientation and finishing'],[
 ['H01 / H02 plates','PETG or PA6','6 / 50% gyroid','Flat exterior on bed. Keep post holes vertical.'],
 ['H03 matched jaws','PA6 preferred','6 / 60% gyroid','Knuckle down. Inspect the short 1.6 lip overhang.'],
 ['H05 / H06 sleeves, clamps','PA6 / PETG','5 / 70%','Sleeves upright. Clamp grooves face upward.'],
 ['R02 / R03 cheeks','PA6 preferred','6 / 80%','Bosses up. Inspect the blind bore roofs.'],
 ['R04–06 rings and lock','PA6','6 / 100%','Shaft axis up. Clear both nut openings.'],
 ['G01 / G02 enclosure','PETG or PA6','5 / 45–50%','Open wall upright. Mount outer face down.'],
 ['G05 spacers','PA6','5 / 100%','Flat annular face on bed. Lap as a pair.'],
 ['G14 / G15 pinions','PA6 preferred','6 / 100%','Teeth down, hub up. Keep supports off flanks.'],
 ['G42 / G45 wheels','PA6 preferred','6 / 65–80%','Flat web down. Use solid rims and hub modifiers.']],36,13.8)
y=581
for j,(title,s) in enumerate([
 ('Before slicing','Print 23 nominal files, one per instance. Choose only one H03U/L pair. The 12 other jaw files are alternatives. STLs are already oriented and translated to the bed. Enable local support only if your printer fails at a bridge.'),
 ('Check the inserts','H02 STL has Ø5.3 cold pilots for ten Ø6 × 6 brass inserts. STEP shows finished envelopes. Test the chosen insert on scrap and adapt pilots to its datasheet. Heat-set H07 from the wet side, G60 from the dry side.'),
 ('Measure actual parts','Dry PA6 and condition before gauging. Trial Ø22.04 seats and Ø8 bores first. Adjust hole compensation locally. Aim for ≤0.10 axis error and ≤0.15 track error. Remove seam ridges and check bearing retention before running.')]):
 X=52+j*371;label(X,y,title.upper());para(X,y+28,342,s,14.1)
page('Commissioning and limits of the model','05   /   Verification')
pic('train',58,151,467,340)
label(58,541,'CHECKED DIGITALLY')
para(58,568,467,'All four STEP imports passed solid validation. The complete model contains 91 solids. All 35 print meshes are single closed volumes. The two small shaft-contact flags from tessellation had zero common volume in the exact solids.',14.5)
para(58,687,467,'The jaw opening sweep used 2° steps to 50°, without tube or latch hardware. Gear checks sampled 61 phases and seven depths per pair on the symmetric half. These tests use nominal geometry.',14)
y=155
for i,(t,b) in enumerate([
 ('Confirm the manual drive','With power isolated, check that the layshaft cannot bind, the pin ends stay contained and the output turns freely. Measure 45 and 56 centres. Inspect clearances at every tooth and through the full axial stack.'),
 ('Gauge both roller paths','With no tube, put a feeler stack between roller and track. Rotate by hand and measure both halves near the seam, arc centre and ends. Start loose. A 5.5 gap will not close a 5 mm double wall.'),
 ('Prove closure with water','Use the 4.0 pair as the design target for a measured 2.5 wall. Confirm shutoff at several angular positions with no drive power. Inspect for flattening at the clamps, hose walking and visible damage.'),
 ('Test under controlled load','Guard moving parts and keep fluid out of the drive. Check for skipping, warming, wear, leakage and any drift in gap. Stop at binding or damage. Establish torque margin, duty cycle and delivery repeatability on the bench.'),
 ('Record the build','Record the tubing batch, wall, measured gap, backlash and flow. Validate cleanability and food suitability independently. Replace worn tubing. Do not depend on the shielded bearings to contain a tube rupture.')]):
 y=step(572,y,574,str(i+1).zfill(2),t,b)
print('end',num,y)
c.save()
