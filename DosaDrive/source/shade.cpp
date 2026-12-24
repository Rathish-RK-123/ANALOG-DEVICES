#include <cmath>
#include <vector>
#include <algorithm>
using namespace std;
struct Pixel {float z=-1e8,x=0,y=0,n=0,c[3]={};int i=-1;};
extern "C" void render(int w,int h,int N,float* tri,unsigned char* pixels){
 vector<Pixel> buf(w*h);
 for(int i=0;i<N;i++,tri+=13){
 float x=tri[0],y=tri[1],z=tri[2],a=tri[3]-x,b=tri[4]-y,c=tri[5]-z,d=tri[6]-x,e=tri[7]-y,f=tri[8]-z;
 float det=a*e-b*d;if(det<1e-6)continue;
 float nx=(b*f-c*e),ny=(c*d-a*f),mag=sqrt(nx*nx+ny*ny+det*det);nx/=mag;ny/=mag;float nz=det/mag;
 int xe=min(w-1,(int)(x+max({0.f,a,d}))),ye=min(h-1,(int)(y+max({0.f,b,e})));
 for(int Y=max(0,(int)(y+min({0.f,b,e})));Y<=ye;Y++)for(int X=max(0,(int)(x+min({0.f,a,d})));X<=xe;X++){
 float u=((X-x)*e-(Y-y)*d)/det,v=(a*(Y-y)-b*(X-x))/det;
 if(u<-.00001||v<-.00001||u+v>1.00001)continue;
 auto &p=buf[Y*w+X];float dep=z+c*u+v*f;if(dep<p.z)continue;
 p.z=dep;p.i=tri[12];p.x=nx;p.y=ny;p.n=nz;
 float t=.65+.37*max(0.f,-.42f*nx-.62f*ny+.65f*nz)+.11*ny;
 float shine=28*pow(max(0.f,-.27f*nx-.35f*ny+.897f*nz),23);
 for(int k=0;k<3;k++)p.c[k]=tri[9+k]*t+shine;
 }}
 for(int j=0;j<w*h;j++){
 auto &p=buf[j];if(p.i<0)continue;
 float ao=0,edge=1;
 int X=j%w,Y=j/w;
 for(int k=0;k<24;k++){
 float r=2+(k%6)*(k%6)*1.8;
 int dx=round(cos(k*2.4)*r),dy=round(sin(k*2.4)*r);
 if(X+dx<0||X+dx>=w||Y+dy<0||Y+dy>=h)continue;
 auto &q=buf[j+dx+dy*w];float dz=q.z-p.z;
 if(q.i>=0)ao+=max(0.f,(dx*p.x+dy*p.y+dz*p.n)/sqrt(r*r+dz*dz)-.07f)/(1+.015*abs(dz));
 if(r<3&&(p.i!=q.i||abs(dz)>7||q.x*p.x+q.y*p.y+q.n*p.n<.8))edge=.63;
 }
 for(int k=0;k<3;k++)pixels[j*4+k]=min(255.f,max(0.f,p.c[k]*(1-ao*.042f)*edge));pixels[j*4+3]=255;
 }}
