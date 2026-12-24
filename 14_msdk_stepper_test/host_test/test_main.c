/* Host simulation of main.c: three motors, three limit switches, UART, TMR0, flash.
 * Software only; it proves nothing about wiring, motors or mechanics. */
#define main fw_main
#include "../main.c"
#undef main
mxc_gpio_regs_t sim_p0, sim_p2; mxc_tmr_regs_t sim_tmr;
static uint64_t now, async_end; static uint32_t out0, out2;
static unsigned step_us = 2; /* simulated time per timer read */

typedef struct { long pos, sw, hyst, pulses, maxpos, hits; int pressed, stuck, forced, chatter, glitch_at, glitched, rehit_at;
                 uint64_t first, last, min_gap, max_gap; long acts; int was; } motor_t;
#define ACT(m) do{ if((m)->pressed && !(m)->was) (m)->acts++; (m)->was=(m)->pressed; }while(0)
static motor_t X, Y, Z;
static long relay_on, switches; static int last_axis, chatter_n;
static char out[60000]; static int olen; static char in[64]; static int ih, it;
static const motor_t *inj_m; static long inj_at; static const char *inj;
static void feed(const char *s){ ih=it=0; while(*s) in[it++]=*s++; }

static void motor_step(motor_t *m, int toward, int axis){
  m->pos += toward ? 1 : -1; m->pulses++;
  if(m->pos>m->maxpos) m->maxpos=m->pos;
  if(m->pulses==1) m->first=now;
  else { uint64_t g=now-m->last; if(!m->min_gap||g<m->min_gap) m->min_gap=g; if(g>m->max_gap) m->max_gap=g; }
  m->last=now;
  if(last_axis && last_axis!=axis) switches++;
  last_axis=axis;
  if(m->pos>=m->sw) m->pressed=1; else if(m->pos<m->sw-m->hyst && !m->stuck) m->pressed=0;
  ACT(m);
  if(m==inj_m && m->pulses==inj_at) feed(inj);
}
static int motor_in(motor_t *m, int toward_now){
  if(m->forced>=0) return m->forced;
  if(m->glitch_at && !m->glitched && m->pos==m->glitch_at){ m->glitched=1; return 1; }
  if(m->chatter && m->pos>m->sw-m->chatter && m->pos<m->sw) return (++chatter_n)&1;
  if(m->rehit_at && !toward_now && m->pulses>m->sw && m->pos<=m->rehit_at) return 1;
  return m->pressed;
}
int MXC_GPIO_Config(const mxc_gpio_cfg_t *c){ c->port->vssel|=c->mask; if(c->pad==MXC_GPIO_PAD_PULL_UP){c->port->inen|=c->mask;c->port->padctrl0|=c->mask;} return 0; }
void MXC_GPIO_OutSet(mxc_gpio_regs_t *p, uint32_t m){ uint32_t *o=p==&sim_p0?&out0:&out2, rise=m&~*o; *o|=m;
  if(p==&sim_p0){ if(rise&X_STEP) motor_step(&X, ((out0&X_DIR)!=0)==X_HOME_CW, 1); }
  else { if(rise&Y_STEP) motor_step(&Y, ((out2&Y_DIR)!=0)==Y_HOME_CW, 2); if(rise&Z_STEP) motor_step(&Z, ((out2&Z_DIR)!=0)==Z_HOME_CW, 3); if(rise&RELAY_PIN) relay_on++; } }
void MXC_GPIO_OutClr(mxc_gpio_regs_t *p, uint32_t m){ *(p==&sim_p0?&out0:&out2)&=~m; }
uint32_t MXC_GPIO_InGet(mxc_gpio_regs_t *p, uint32_t m){
  if(p==X_LIMIT_PORT && m==X_LIMIT_PIN) return motor_in(&X, ((out0&X_DIR)!=0)==X_HOME_CW)?m:0;
  if(p==Y_LIMIT_PORT && m==Y_LIMIT_PIN) return motor_in(&Y, ((out2&Y_DIR)!=0)==Y_HOME_CW)?m:0;
  if(p==Z_LIMIT_PORT && m==Z_LIMIT_PIN) return motor_in(&Z, ((out2&Z_DIR)!=0)==Z_HOME_CW)?m:0;
  return 0; }
int MXC_TMR_Init(mxc_tmr_regs_t *t, mxc_tmr_cfg_t *c, bool p){(void)t;(void)c;(void)p;return 0;}
void MXC_TMR_Start(mxc_tmr_regs_t *t){(void)t;}
uint32_t MXC_TMR_GetCount(mxc_tmr_regs_t *t){(void)t; now+=step_us; return (uint32_t)(now*60);}
int MXC_Delay(uint32_t u){ now+=u; return 0; }
int MXC_DelayAsync(uint32_t u, void *c){(void)c; async_end=now+u; return 0;}
static const char *inj_delay;
int MXC_DelayCheck(void){ now+=100; if(inj_delay){ feed(inj_delay); inj_delay=0; } return now<async_end?E_BUSY:0; }
void MXC_DelayAbort(void){} void MXC_DelayHandler(void){}
int MXC_UART_Init(int a,int b,int c){(void)a;(void)b;(void)c;return 0;} void MXC_UART_ClearRXFIFO(int u){(void)u;}
int MXC_UART_WriteCharacter(int u,uint8_t c){(void)u; if(olen<(int)sizeof(out)-1) out[olen++]=c; return 0;}
int MXC_UART_WriteCharacterRaw(int u,uint8_t c){ return MXC_UART_WriteCharacter(u,c); }
unsigned MXC_UART_GetTXFIFOAvailable(int u){(void)u; return 1;}
unsigned MXC_UART_GetRXFIFOAvailable(int u){(void)u; return it-ih;}
int MXC_UART_ReadCharacterRaw(int u){(void)u; return ih<it?in[ih++]:-1;}
static unsigned char sim_flash[CAL_FLASH_SIZE]; static int erases, writes, flash_fail;
void MXC_FLC_Read(int a, void *b, int n){ memcpy(b, sim_flash+((uint32_t)a-CAL_FLASH_ADDR), n); }
int MXC_FLC_PageErase(uint32_t a){ if(a!=CAL_FLASH_ADDR) return -1; erases++; memset(sim_flash,0xFF,sizeof sim_flash); return 0; }
int MXC_FLC_Write(uint32_t a, uint32_t n, uint32_t *b){
  if (a < CAL_FLASH_ADDR || a - CAL_FLASH_ADDR + n > sizeof sim_flash) return -1;
  writes++;
  unsigned char *p=(void*)b;
  /* Simulate loss of power after the first 16-byte flash line. */
  for(uint32_t i=0;i<(flash_fail ? 16 : n);i++) sim_flash[a-CAL_FLASH_ADDR+i]&=p[i];
  return flash_fail ? -1 : 0;
}

static void one(motor_t *m){ m->pulses=0; m->maxpos=m->pos; m->min_gap=m->max_gap=0; m->acts=0; m->was=m->pressed; }
static void counts(void){ one(&X); one(&Y); one(&Z); relay_on=switches=0; last_axis=0; }
static void clear_out(void){ olen=0; memset(out,0,sizeof out); }
/* Reset or power cycle: RAM is lost, flash and the arm positions are not. */
static void ram_reset(void){ home_offset=y_home_offset=0; home_offset_ok=y_home_offset_ok=0; startup_home_ready=y_startup_ready=0;
  home_emergency=HOME_EMERGENCY_PULSES; home_seek_us=HOME_SEEK_LOW_US; y_seek_us=Y_FAST_SEEK_LOW_US; z_seek_us=z_return_us=Z_CAL_LOW_US;
  home_return_us=HOME_RETURN_LOW_US; y_return_us=Y_HOME_RETURN_LOW_US; home_timeout_ms=HOME_SEEK_TIMEOUT_MS; z_last_dist=0;
  at_center=1; center_commanded=0; x_ref_valid=y_ref_valid=0; x_pos=0; stop_requested=0;
  home_state=HS_IDLE; home_last=HOME_OK; cal_active=0; rxlen=0; rx_overflow=0; ih=it=0; inj_m=0; inj_at=-1; clear_out(); counts(); }
static void motor_reset(motor_t *m, long sw){ memset(m,0,sizeof *m); m->sw=sw; m->hyst=20; m->forced=-1; }
static void reset(void){ memset(sim_flash,0xFF,sizeof sim_flash); erases=writes=flash_fail=0; step_us=2; motor_reset(&X,3000); motor_reset(&Y,9000); motor_reset(&Z,6000); ram_reset(); }
static void real(void){ reset(); X.sw=7403; Y.sw=24477; Z.sw=17297; }
static void send(const char *s){ clear_out(); feed(s); poll_uart(0); }
static int has(const char *s){ return strstr(out,s)!=0; }
static int in_order(const char *const *v){ const char *p=out; for(;*v;v++){ p=strstr(p,*v); if(!p) return 0; p+=strlen(*v);} return 1; }
static long diff_after(const char *tag){ const char *p=strstr(out,tag); if(p) p=strstr(p,"DIFFERENCE="); return p?atol(p+11):99999; }
static int fails,total;
#define CHECK(n,c) do{ int ok=(c); total++; printf("%s  %s\n",ok?"PASS":"FAIL",n); if(!ok){fails++; printf("x=%ld/%ld y=%ld/%ld z=%ld/%ld relay=%ld\n%s",X.pos,X.pulses,Y.pos,Y.pulses,Z.pos,Z.pulses,relay_on,out);} }while(0)
#define HOMED (X.pos==0 && Y.pos==0 && Z.pos==0)
#define IDLE_OUTPUTS (!relay_on && !(out0&X_STEP) && !(out2&(Y_STEP|Z_STEP)))
#define BLOCKED (!home_offset_ok && !y_home_offset_ok && !x_ref_valid && !y_ref_valid)
#define PYCMD() do{ send("CENTER"); send("PY"); }while(0)
#define ONE_CONTACT (X.acts==1 && Y.acts==1 && Z.acts==1)
#define STILL (!X.pulses && !Y.pulses && !Z.pulses)

int main(void){
  reset(); limit_gpio_ok=limit_init(); y_limit_gpio_ok=y_limit_init(); z_limit_gpio_ok=z_limit_init(); timer_init();
  CHECK("pins and directions", limit_gpio_ok&&y_limit_gpio_ok&&z_limit_gpio_ok&&timer_hw_ok&&Z_LIMIT_PORT==MXC_GPIO2&&Z_LIMIT_PIN==(1u<<8)&&!X_HOME_CW&&!Y_HOME_CW&&!Z_HOME_CW);

  real(); static const char *const order[]={"SEEK PLAN","X/Y/Z: SEEK CCW TOGETHER","ALL LIMITS DETECTED","SEEK TIME:","X CALIBRATED DISTANCE: 7403","Y CALIBRATED START-TO-SWITCH DISTANCE: 24477","Z CALIBRATED DISTANCE: 17297","RETURN PLAN","RETURNING TO CENTER","RETURN TIME:","XYZ HOMING SUCCESS","SAVED TO FLASH AND VERIFIED",0};
  PYCMD(); CHECK("PY: order, all three offsets saved", in_order(order)&&home_offset==7403&&y_home_offset==24477&&z_last_dist==17297&&!erases&&writes==1);
  CHECK("exactly one switch activation per axis", ONE_CONTACT);
  CHECK("each stops on first HIGH; returns by the same count", X.maxpos==7403&&Y.maxpos==24477&&Z.maxpos==17297&&X.pulses==14806&&Y.pulses==48954&&Z.pulses==34594&&HOMED&&IDLE_OUTPUTS&&at_center);
  CHECK("all three start together and interleave", X.first<Y.first+100&&Z.first<Y.first+100&&switches>40000);
  CHECK("never faster than the fastest settings", X.min_gap>=1000&&Y.min_gap>=300&&Z.min_gap>=600);
  const unsigned steps[]={2,7,12};
  for(int i=0;i<3;i++){ real(); step_us=steps[i]; PYCMD(); long s1=diff_after("SEEK TIME:"), r1=diff_after("RETURN TIME:");
    printf("      sim timer step %u us: seek diff %ld ms, return diff %ld ms\n",steps[i],s1,r1);
    CHECK("first run: seek and return arrive within 50 ms, one contact", s1<50&&r1<50&&ONE_CONTACT&&HOMED);
    counts(); send("HOME"); CHECK("HOME: same, returns by saved X/Y", has("HOME OK")&&diff_after("SEEK TIME:")<50&&diff_after("RETURN TIME:")<50&&ONE_CONTACT&&HOMED); }
  send("HSTAT"); CHECK("HSTAT shows Z", has("Z SWITCH=RELEASED PIN=P2.8")&&has("LAST_DIST=17297"));

  reset(); PYCMD(); CHECK("travel unlike nominal still calibrates", home_offset==3000&&y_home_offset==9000&&HOMED&&ONE_CONTACT);
  ram_reset(); boot_autohome(); CHECK("boot: load all offsets with motors idle", has("STORAGE: VALID")&&home_offset==3000&&y_home_offset==9000&&z_last_dist==6000&&home_offset_ok&&y_home_offset_ok&&STILL&&!relay_on&&writes==1&&!erases);
  counts(); send("DOSA\n"); CHECK("first DOSA homes with saved offsets", has("DOSA DONE")&&relay_on==1&&HOMED&&has("HOMING SUCCESS")&&writes==1&&!erases);
  counts(); send("DOSA\n"); CHECK("next DOSA homes XYZ before dispensing", has("DOSA DONE")&&strstr(out,"XYZ HOMING SUCCESS")<strstr(out,"DISPENSING")&&HOMED);
  counts(); send("SPIRAL"); CHECK("SPIRAL homes, no relay", has("SPIRAL DONE")&&!relay_on&&HOMED);

  { motor_t *who[]={&X,&Y,&Z}; long at[]={1000,12000,8000, 3600,30000,20000}; const char *nm[]={"X seek","Y seek","Z seek","X near switch/return","Y return","Z return"};
    for(int i=0;i<6;i++){ char n[80]; reset(); inj_m=who[i%3]; inj_at=i<3?at[i]/6:(i==3?4000:i==4?12000:8000); inj="STOP"; PYCMD(); snprintf(n,sizeof n,"STOP during %s halts all",nm[i]);
      CHECK(n, has("STOPPED")&&who[i%3]->pulses<=inj_at+1&&BLOCKED&&!erases&&IDLE_OUTPUTS&&!at_center); } }
  counts(); send("DOSA\n"); CHECK("DOSA blocked after failed PY", STILL&&!relay_on&&has("ERR"));
  reset(); inj_m=0; feed("STOP"); clear_out(); poll_uart(0); CHECK("STOP while idle", has("IDLE")&&STILL);

  { const char *nm[]={"X","Y","Z"}; motor_t *who[]={&X,&Y,&Z};
    for(int i=0;i<3;i++){ char n[90], tag[40];
      reset(); who[i]->forced=0; PYCMD(); snprintf(tag,sizeof tag,"%s: ERR ",nm[i]); snprintf(n,sizeof n,"%s switch never triggers: fault named, all halt, DOSA blocked",nm[i]);
      CHECK(n, has(tag)&&(has("TIMEOUT")||has("EMERGENCY LIMIT"))&&who[i]->pulses<=100000&&BLOCKED&&IDLE_OUTPUTS&&!erases);
      reset(); who[i]->forced=1; PYCMD(); snprintf(tag,sizeof tag,"%s: SWITCH NOT",nm[i]); snprintf(n,sizeof n,"%s active at start: nothing moves",nm[i]); CHECK(n, has(tag)&&STILL&&BLOCKED);
      reset(); who[i]->stuck=1; PYCMD(); snprintf(tag,sizeof tag,"%s: ERR SWITCH ACTIVE AFTER",nm[i]); snprintf(n,sizeof n,"%s does not release on return: bounded",nm[i]);
      CHECK(n, has(tag)&&BLOCKED&&IDLE_OUTPUTS&&!erases); } }
  reset(); Z.rehit_at=100; PYCMD(); CHECK("Z trips again during return: abort", has("Z: ERR SWITCH ACTIVE AFTER")&&BLOCKED&&!erases);
  reset(); X.glitch_at=1000; Y.glitch_at=1500; Z.glitch_at=2000; PYCMD(); CHECK("one-sample glitches rejected", home_offset==3000&&y_home_offset==9000&&HOMED&&ONE_CONTACT);
  reset(); Y.chatter=60; PYCMD(); CHECK("heavy chatter aborts all", has("GLITCHES")&&BLOCKED&&IDLE_OUTPUTS);
  reset(); step_us=5000000; PYCMD(); CHECK("stalled time: TIMEOUT", has("TIMEOUT")&&BLOCKED&&IDLE_OUTPUTS);

  reset(); boot_autohome(); CHECK("boot with blank flash: no motion", has("NOT FOUND")&&STILL);
  reset(); flash_fail=1; PYCMD(); CHECK("flash write failure reported and cycle blocked", has("FLASH SAVE/VERIFY FAILED")&&BLOCKED);
  reset(); PYCMD(); PYCMD(); CHECK("unchanged calibration: no second write", writes==1&&!erases&&has("NO FLASH WRITE"));
  ram_reset(); boot_autohome(); send("PY");
  CHECK("PY without CENTER leaves saved offsets usable", has("SEND CENTER BEFORE PY")&&STILL&&home_offset_ok&&writes==1);
  send("CENTER"); send("DOSA\n");
  CHECK("CENTER alone leaves flash intact and pauses cycles", has("RECALIBRATION PENDING")&&STILL&&writes==1&&!erases);
  ram_reset(); boot_autohome();
  CHECK("power cycle after CENTER recovers old offsets", has("STORAGE: VALID")&&home_offset==3000&&STILL);
  X.sw=3100; flash_fail=1; PYCMD(); ram_reset(); boot_autohome();
  CHECK("interrupted replacement falls back to previous record", has("STORAGE: VALID")&&home_offset==3000&&STILL&&writes==2&&!erases);
  flash_fail=0; PYCMD(); ram_reset(); boot_autohome();
  CHECK("successful replacement reloads newest XYZ record", has("STORAGE: VALID")&&home_offset==3100&&STILL&&writes==3&&!erases);
  Z.forced=1; send("HOME");
  CHECK("failed HOME keeps saved calibration", has("HOMING FAILED")&&home_offset_ok&&y_home_offset_ok&&z_last_dist==6000&&writes==3&&!erases);
  Z.forced=-1; send("HOME");
  CHECK("HOME can retry using the same offsets", has("HOME OK")&&HOMED&&writes==3&&!erases);
  send("CALCLEAR"); ram_reset(); boot_autohome(); CHECK("CALCLEAR erases all saved records", has("NOT FOUND")&&STILL&&erases==1);
  reset(); send("HCAL"); CHECK("HCAL: X only, one contact", has("HCAL READY")&&X.acts==1&&X.pos==3000&&!Y.pulses&&!Z.pulses);
  send("HJOG CW 500\n"); CHECK("HJOG", has("HJOG OK OFFSET 500")); send("HACCEPT"); CHECK("HACCEPT", has("OFFSET 500 ACCEPTED"));
  reset(); send("HSET ZSEEK 399\n"); CHECK("ZSEEK floor", has("ERR RANGE")&&z_seek_us==600);
  real(); send("HSET ZSEEK 500\n"); send("HSET ZRETURN 400\n"); PYCMD(); CHECK("faster Z shortens the plan, still calibrates", has("Z=50")&&has("Z=400")&&home_offset==7403&&HOMED&&diff_after("SEEK TIME:")<50&&diff_after("RETURN TIME:")<50&&Z.min_gap>=400);
  real(); PYCMD(); printf("---- report at the measured travel (simulated time) ----\n%s",out);

  /* ================= multi-dosa: size and quantity ================= */
  { /* command parser */
    static const struct { const char *c; int n, large; } good[]={
      {"SMALL",1,0},{"LARGE",1,1},{"DOSA",1,1},{"1 SMALL",1,0},{"2 SMALL",2,0},{"3 SMALL",3,0},
      {"1 LARGE",1,1},{"2 LARGE",2,1},{"3 LARGE",3,1},{"  3   LARGE  ",3,1},{"2\tSMALL",2,0} };
    int okp=1; for(unsigned i=0;i<sizeof good/sizeof *good;i++){ int n=0,l=-1; char b[40]; snprintf(b,sizeof b,"%s",good[i].c);
      if(parse_dosa(b,&n,&l)!=1||n!=good[i].n||l!=good[i].large){ okp=0; printf("      parse failed: '%s'\n",good[i].c);} }
    CHECK("parser: all 7 commands, spaces and tabs accepted", okp);
    static const char *const bad[]={"0 SMALL","4 SMALL","10 SMALL","03 SMALL","2","2 MEDIUM","SMALL 2","LARGE 3","DOSA 2","2 DOSA","1 2 SMALL","2 SMALL X","2 2","SMALL SMALL","2.5 LARGE","2 SMALLL"};
    okp=1; for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){ int n=0,l=0; char b[40]; snprintf(b,sizeof b,"%s",bad[i]);
      if(parse_dosa(b,&n,&l)==1){ okp=0; printf("      wrongly accepted: '%s'\n",bad[i]);} }
    CHECK("parser: 16 malformed or out-of-range commands rejected", okp);
    int n,l; char b1[]="-1 SMALL", b2[]="MOVE X CW 5 600", b3[]="DOSAX", b4[]="HOME";
    CHECK("parser: unrelated commands are left alone", parse_dosa(b1,&n,&l)==0&&parse_dosa(b2,&n,&l)==0&&parse_dosa(b3,&n,&l)==0&&parse_dosa(b4,&n,&l)==0);
  }
  { /* nothing runs while the user is still typing, and bad lines never move anything */
    static const char *const lines[]={"0 SMALL\n","4 LARGE\n","SMALL 2\n","DOSA 2\n","2 DOSA\n","2 MEDIUM\n","2\n","99 LARGE\n","3 SMALLL\n"};
    int okb=1; for(unsigned i=0;i<sizeof lines/sizeof *lines;i++){ real(); PYCMD(); counts(); send(lines[i]); if(!(STILL&&!relay_on&&has("ERR"))){ okb=0; printf("      moved or no error: %s",lines[i]); } }
    CHECK("malformed lines: error, no motion, no relay", okb);
    real(); PYCMD(); counts(); send("2 SMALL"); int a=STILL&&!relay_on&&!has("DOSA PLAN"); send("SMALL"); int b=STILL&&!relay_on; send("LARGE"); int c=STILL&&!relay_on; send("DOSA");
    CHECK("typing without Enter never starts a cycle", a&&b&&c&&STILL&&!relay_on);
    real(); PYCMD(); counts(); send("2 small\n"); CHECK("lower case accepted after Enter", has("DOSA PLAN: COUNT=2 SIZE=SMALL")&&relay_on==2);
  }
  { /* geometry from the rounded joint pulses: radius, pitch and the 50 mm edge gap */
    const struct { float r; int large; } sz[2]={{DOSA_SMALL_RADIUS_MM,0},{DOSA_LARGE_RADIUS_MM,1}};
    for(int si=0;si<2;si++) for(int cnt=1;cnt<=3;cnt++){
      real(); PYCMD(); dosa_pos_t d[3]; dosa_layout(d,cnt,sz[si].r,sz[si].large);
      int okk=1; double gapmin=1e9, gapmax=-1e9, err=0, rerr=0; char buf[120]; int reach=1;
      for(int k=0;k<cnt;k++){
        int m=make_dosa(&d[k],sz[si].r,1); if(m!=1) reach=0;
        if(m==1){ const double sh=d[k].center.x*2*PI/X_PULSES_PER_REV, el=d[k].center.z*2*PI/Z_PULSES_PER_REV;
          const double fx=L1_MM*cos(sh)+L2_MM*cos(sh+el), fy=L1_MM*sin(sh)+L2_MM*sin(sh+el);
          err=fmax(err,hypot(fx-d[k].x,fy-d[k].y)); d[k].x=(float)fx; d[k].y=(float)fy; /* realised centre */
          joint_steps_t end; walk_spiral(0,d[k].x,d[k].y,sz[si].r,&end,NULL); /* end of the spiral = (cx+R, cy) */
          const double es=end.x*2*PI/X_PULSES_PER_REV, ee=end.z*2*PI/Z_PULSES_PER_REV;
          rerr=fmax(rerr,fabs(hypot(L1_MM*cos(es)+L2_MM*cos(es+ee)-fx, L1_MM*sin(es)+L2_MM*sin(es+ee)-fy)-sz[si].r)); } }
      for(int k=1;k<cnt;k++){ double g=hypot(d[k].x-d[k-1].x,d[k].y-d[k-1].y)-2*sz[si].r; gapmin=fmin(gapmin,g); gapmax=fmax(gapmax,g); }
      if(cnt>1) okk=gapmin>49.5&&gapmax<50.5; if(cnt>2){ double g=hypot(d[2].x-d[0].x,d[2].y-d[0].y)-2*sz[si].r; okk=okk&&g>=49.5; }
      okk=okk&&err<0.3&&rerr<0.3;
      /* the arm reaches it; whether it may go there is the switch check */
      long xt=0,zt=0; for(int k=0;k<cnt;k++){ long a=(long)d[0].center.x-d[k].lo.x, c=(long)d[0].center.z-d[k].lo.z; if(a>xt)xt=a; if(c>zt)zt=c; }
      snprintf(buf,sizeof buf,"%s x%d: R=%.0f pitch=%.0f gap %.2f..%.2f mm, centre err %.2f, radius err %.2f, IK %s, X toward switch %ld of %ld",sz[si].large?"LARGE":"SMALL",cnt,sz[si].r,2*sz[si].r+DOSA_EDGE_GAP_MM,cnt>1?gapmin:0.0,cnt>1?gapmax:0.0,err,rerr,reach?"ok":"UNREACHABLE",xt,(long)X_NOMINAL_PULSES);
      printf("      %s\n",buf);
      CHECK(buf, reach?okk:(sz[si].large&&cnt==3)); }
    /* a straight row of three LARGE dosas is outside the arm's reach */
    real(); dosa_pos_t s3[3]; dosa_layout(s3,3,75,1); s3[2].x=s3[1].x+(s3[1].x-s3[0].x); s3[2].y=s3[1].y+(s3[1].y-s3[0].y);
    CHECK("straight row of 3 LARGE fails IK/spiral validation", make_dosa(&s3[0],75,1)==1&&make_dosa(&s3[1],75,1)==1&&make_dosa(&s3[2],75,1)!=1);
    CHECK("SPIRAL radius stays 48 mm", OUTER_RADIUS_MM==48.0f);
  }
  { /* dosa-to-dosa hops: 1.4x faster than the old 600 ms (770 ms large); never below the 110 us step-period floor */
    int okh=1; for(int si=0;si<2;si++){ const float R=si?75:50; dosa_pos_t d[3]; real(); PYCMD(); dosa_layout(d,3,R,si); for(int k=0;k<3;k++) make_dosa(&d[k],R,1);
      for(int k=1;k<(si?2:3);k++){ counts(); uint64_t t0=now; move_between(d[k-1].center,d[k].center,dosa_hop_ms(2*R+DOSA_EDGE_GAP_MM));
        printf("      %s hop %d->%d: %lu ms planned, %llu ms simulated, X gap %llu us, Z gap %llu us\n",si?"LARGE":"SMALL",k,k+1,(unsigned long)dosa_hop_ms(2*R+DOSA_EDGE_GAP_MM),(unsigned long long)((now-t0)/1000),(unsigned long long)X.min_gap,(unsigned long long)Z.min_gap);
        if(X.min_gap<HIGH_US+MIN_LOW_US||Z.min_gap<HIGH_US+MIN_LOW_US) okh=0; } }
    CHECK("hop step rates never below the 110 us floor", okh);
    CHECK("hop times are 1/1.4 of the old values", dosa_hop_ms(150)==430&&dosa_hop_ms(200)==550&&dosa_hop_ms(200)%TRANSITION_SLICE_MS==0&&TRANSFER_MS==430&&RETURN_MS==1430&&Y_CRUISE_LOW_US==429);
    { dosa_pos_t d; d.x=161.22f; d.y=161.22f; real(); PYCMD(); joint_steps_t e; uint64_t t0=now; int r=walk_spiral(1,d.x,d.y,48.0f,&e,NULL); printf("      SPIRAL_SIM_US=%llu\n",(unsigned long long)(now-t0));
      CHECK("spiral constants unchanged", r==1&&BASE_SPEED_RAD_FRAME==0.15f&&EDGE_SPEED_RATIO==0.15f&&DECEL_EXPONENT==1.0f); } }
  { /* full simulated cycles: every size and quantity ends back at the start */
    for(int si=0;si<2;si++) for(int cnt=1;cnt<=3;cnt++){ char cmd[24], n[100]; snprintf(cmd,sizeof cmd,"%d %s\n",cnt,si?"LARGE":"SMALL");
      real(); PYCMD(); send("HSTAT"); counts(); send(cmd);
      if(si&&cnt==3){ snprintf(n,sizeof n,"3 LARGE rejected before any movement (X switch)"); CHECK(n,has("ERR DOSA 3 PATH REACHES X OR Z LIMIT SWITCH")&&has("NO MOTION")&&STILL&&!relay_on&&at_center); }
      else { snprintf(n,sizeof n,"%d %s: %d dosas dispensed, XYZ back at start, no switch trip",cnt,si?"LARGE":"SMALL",cnt);
        CHECK(n,has("DOSA DONE; AT START")&&relay_on==cnt&&HOMED&&at_center&&!has("ERR")&&!has("LIMIT SWITCH ACTIVE")); } }
    for(int si=0;si<2;si++) for(int cnt=1;cnt<=3;cnt++){ if(si&&cnt==3) continue; char cmd[24]; snprintf(cmd,sizeof cmd,"%d %s\n",cnt,si?"LARGE":"SMALL");
      real(); PYCMD(); send("HSTAT"); startup_home_ready=y_startup_ready=1; counts(); send(cmd);
      printf("      %s: fastest X step gap %llu us, Z %llu us (floor %lu us)\n",cmd,(unsigned long long)X.min_gap,(unsigned long long)Z.min_gap,(unsigned long)(HIGH_US+MIN_LOW_US)); }
    real(); PYCMD(); startup_home_ready=y_startup_ready=1; counts(); send("SPIRAL"); printf("      SPIRAL (48 mm, unchanged): fastest X step gap %llu us, Z %llu us\n",(unsigned long long)X.min_gap,(unsigned long long)Z.min_gap);
    { real(); PYCMD(); startup_home_ready=y_startup_ready=1; counts(); X.sw=3000; send("2 SMALL\n");
      CHECK("spiral stops if X reaches its limit switch", has("ERR LIMIT SWITCH ACTIVE DURING MOTION")&&relay_on==1&&!has("DOSA DONE")&&X.pos<3100&&X.pos>=3000&&!(out0&X_STEP)&&!at_center); }
    real(); PYCMD(); counts(); send("DOSA\n"); CHECK("DOSA = 1 LARGE", has("COUNT=1 SIZE=LARGE DIAMETER=150")&&has("DOSA DONE")&&relay_on==1&&HOMED);
    real(); PYCMD(); counts(); send("LARGE\n"); CHECK("LARGE = 1 LARGE", has("COUNT=1 SIZE=LARGE")&&relay_on==1);
    real(); PYCMD(); counts(); send("SMALL\n"); CHECK("SMALL = 1 SMALL, 100 mm, 150 mm pitch", has("COUNT=1 SIZE=SMALL DIAMETER=100 MM; EDGE GAP=50 MM; PITCH=150")&&relay_on==1);
    real(); PYCMD(); counts(); send("3 SMALL\n"); CHECK("plan lists three centres", has("DOSA 1 CENTER X= 161.2 Y= 161.2")&&has("DOSA 2 CENTER")&&has("DOSA 3 CENTER X= 263.8 Y=-120.7")&&strstr(out,"DOSA PLAN")<strstr(out,"START IN 3 S"));
    real(); PYCMD(); counts(); send("SPIRAL"); CHECK("SPIRAL unchanged: no relay, no nozzle", has("SPIRAL DONE")&&!relay_on&&HOMED);
  }
  { /* STOP stays live in every phase of a multi-dosa cycle */
#define HALTED (has("STOPPED")&&!(out0&X_STEP)&&!(out2&(Y_STEP|Z_STEP|RELAY_PIN))&&!at_center)
    const char *ph[]={"the Y spread of dosa 1","dosa 2","dosa 3"};
    for(int i=0;i<3;i++){ char n[80]; real(); PYCMD(); counts();
      inj_m=&Y; inj_at=48954+3000+i*14000; inj="STOP"; send("3 SMALL\n");
      snprintf(n,sizeof n,"STOP during %s halts all motors and the relay",ph[i]);
      CHECK(n, HALTED&&Y.pulses<=inj_at+1); }
    { real(); PYCMD(); counts(); send("3 SMALL\n"); long total=X.pulses; /* STOP 300 X pulses before the end: the trip back to the start */
      real(); PYCMD(); counts(); inj_m=&X; inj_at=total-300; inj="STOP"; send("3 SMALL\n");
      CHECK("STOP during the final return to start", HALTED&&X.pulses<=inj_at+1&&!has("DOSA DONE")); }
    real(); PYCMD(); counts(); inj_m=&X; inj_at=2*7403+6000; inj="STOP"; send("2 SMALL\n"); CHECK("STOP during the first spiral", HALTED&&X.pulses<=inj_at+1);
    real(); PYCMD(); counts(); inj_delay="STOP"; send("2 LARGE\n"); CHECK("STOP while batter is dispensing: relay off, motors halt", HALTED&&relay_on==1);
    real(); PYCMD(); counts(); send("2 SMALL\nSTOP"); CHECK("STOP in the 3 s start countdown: nothing moves", has("STOPPED")&&STILL&&!relay_on);
  }
  reset(); send("PING"); CHECK("PING", has("PONG")&&STILL);
  printf("%d/%d passed\n",total-fails,total); return fails!=0; }
