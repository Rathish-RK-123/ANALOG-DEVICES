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
int MXC_DelayCheck(void){ now+=100; return now<async_end?E_BUSY:0; }
void MXC_DelayAbort(void){} void MXC_DelayHandler(void){}
int MXC_UART_Init(int a,int b,int c){(void)a;(void)b;(void)c;return 0;} void MXC_UART_ClearRXFIFO(int u){(void)u;}
int MXC_UART_WriteCharacter(int u,uint8_t c){(void)u; if(olen<(int)sizeof(out)-1) out[olen++]=c; return 0;}
int MXC_UART_WriteCharacterRaw(int u,uint8_t c){ return MXC_UART_WriteCharacter(u,c); }
unsigned MXC_UART_GetTXFIFOAvailable(int u){(void)u; return 1;}
unsigned MXC_UART_GetRXFIFOAvailable(int u){(void)u; return it-ih;}
int MXC_UART_ReadCharacterRaw(int u){(void)u; return ih<it?in[ih++]:-1;}
static unsigned char sim_flash[0x4000]; static int erases, flash_fail;
void MXC_FLC_Read(int a, void *b, int n){ memcpy(b, sim_flash+((uint32_t)a-CAL_FLASH_ADDR), n); }
int MXC_FLC_PageErase(uint32_t a){ if(a!=CAL_FLASH_ADDR) return -1; erases++; memset(sim_flash,0xFF,sizeof sim_flash); return 0; }
int MXC_FLC_Write(uint32_t a, uint32_t n, uint32_t *b){ if(flash_fail) return -1; unsigned char *p=(void*)b; for(uint32_t i=0;i<n;i++) sim_flash[a-CAL_FLASH_ADDR+i]&=p[i]; return 0; }

static void one(motor_t *m){ m->pulses=0; m->maxpos=m->pos; m->min_gap=m->max_gap=0; m->acts=0; m->was=m->pressed; }
static void counts(void){ one(&X); one(&Y); one(&Z); relay_on=switches=0; last_axis=0; }
static void clear_out(void){ olen=0; memset(out,0,sizeof out); }
/* Reset or power cycle: RAM is lost, flash and the arm positions are not. */
static void ram_reset(void){ home_offset=y_home_offset=0; home_offset_ok=y_home_offset_ok=0; startup_home_ready=y_startup_ready=0;
  home_emergency=HOME_EMERGENCY_PULSES; home_seek_us=HOME_SEEK_LOW_US; y_seek_us=Y_FAST_SEEK_LOW_US; z_seek_us=z_return_us=Z_CAL_LOW_US;
  home_return_us=HOME_RETURN_LOW_US; y_return_us=Y_HOME_RETURN_LOW_US; home_timeout_ms=HOME_SEEK_TIMEOUT_MS; z_last_dist=0;
  at_center=1; x_ref_valid=y_ref_valid=0; x_pos=0; stop_requested=0;
  home_state=HS_IDLE; home_last=HOME_OK; cal_active=0; rxlen=0; rx_overflow=0; ih=it=0; inj_m=0; inj_at=-1; clear_out(); counts(); }
static void motor_reset(motor_t *m, long sw){ memset(m,0,sizeof *m); m->sw=sw; m->hyst=20; m->forced=-1; }
static void reset(void){ memset(sim_flash,0xFF,sizeof sim_flash); erases=flash_fail=0; step_us=2; motor_reset(&X,3000); motor_reset(&Y,9000); motor_reset(&Z,6000); ram_reset(); }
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
#define ONE_CONTACT (X.acts==1 && Y.acts==1 && Z.acts==1)
#define STILL (!X.pulses && !Y.pulses && !Z.pulses)

int main(void){
  reset(); limit_gpio_ok=limit_init(); y_limit_gpio_ok=y_limit_init(); z_limit_gpio_ok=z_limit_init(); timer_init();
  CHECK("pins and directions", limit_gpio_ok&&y_limit_gpio_ok&&z_limit_gpio_ok&&timer_hw_ok&&Z_LIMIT_PORT==MXC_GPIO2&&Z_LIMIT_PIN==(1u<<8)&&!X_HOME_CW&&!Y_HOME_CW&&!Z_HOME_CW);

  real(); static const char *const order[]={"SEEK PLAN","X/Y/Z: SEEK CCW TOGETHER","ALL LIMITS DETECTED","SEEK TIME:","X CALIBRATED DISTANCE: 7403","Y CALIBRATED START-TO-SWITCH DISTANCE: 24477","Z CALIBRATED DISTANCE: 17297","RETURN PLAN","RETURNING TO CENTER","RETURN TIME:","XYZ HOMING SUCCESS","SAVED TO FLASH AND VERIFIED",0};
  send("PY"); CHECK("PY: order, three counts, X/Y saved", in_order(order)&&home_offset==7403&&y_home_offset==24477&&z_last_dist==17297&&erases==1);
  CHECK("exactly one switch activation per axis", ONE_CONTACT);
  CHECK("each stops on first HIGH; returns by the same count", X.maxpos==7403&&Y.maxpos==24477&&Z.maxpos==17297&&X.pulses==14806&&Y.pulses==48954&&Z.pulses==34594&&HOMED&&IDLE_OUTPUTS&&at_center);
  CHECK("all three start together and interleave", X.first<Y.first+100&&Z.first<Y.first+100&&switches>40000);
  CHECK("never faster than the fastest settings", X.min_gap>=1000&&Y.min_gap>=300&&Z.min_gap>=600);
  const unsigned steps[]={2,7,12};
  for(int i=0;i<3;i++){ real(); step_us=steps[i]; send("PY"); long s1=diff_after("SEEK TIME:"), r1=diff_after("RETURN TIME:");
    printf("      sim timer step %u us: seek diff %ld ms, return diff %ld ms\n",steps[i],s1,r1);
    CHECK("first run: seek and return arrive within 50 ms, one contact", s1<50&&r1<50&&ONE_CONTACT&&HOMED);
    counts(); send("HOME"); CHECK("HOME: same, returns by saved X/Y", has("HOME OK")&&diff_after("SEEK TIME:")<50&&diff_after("RETURN TIME:")<50&&ONE_CONTACT&&HOMED); }
  send("HSTAT"); CHECK("HSTAT shows Z", has("Z SWITCH=RELEASED PIN=P2.8")&&has("LAST_DIST=17297"));

  reset(); send("PY"); CHECK("travel unlike nominal still calibrates", home_offset==3000&&y_home_offset==9000&&HOMED&&ONE_CONTACT);
  ram_reset(); counts(); boot_autohome(); CHECK("boot: home all, wait for DOSA", has("XYZ HOME SUCCESS")&&HOMED&&ONE_CONTACT&&startup_home_ready&&!relay_on);
  counts(); send("DOSA"); CHECK("first DOSA reuses boot homing", has("DOSA DONE")&&relay_on==1&&HOMED&&!has("HOMING SUCCESS"));
  counts(); send("DOSA"); CHECK("next DOSA homes XYZ before dispensing", has("DOSA DONE")&&strstr(out,"XYZ HOMING SUCCESS")<strstr(out,"DISPENSING")&&HOMED);
  counts(); send("SPIRAL"); CHECK("SPIRAL homes, no relay", has("SPIRAL DONE")&&!relay_on&&HOMED);

  { motor_t *who[]={&X,&Y,&Z}; long at[]={1000,12000,8000, 3600,30000,20000}; const char *nm[]={"X seek","Y seek","Z seek","X near switch/return","Y return","Z return"};
    for(int i=0;i<6;i++){ char n[80]; reset(); inj_m=who[i%3]; inj_at=i<3?at[i]/6:(i==3?4000:i==4?12000:8000); inj="STOP"; send("PY"); snprintf(n,sizeof n,"STOP during %s halts all",nm[i]);
      CHECK(n, has("STOPPED")&&who[i%3]->pulses<=inj_at+1&&BLOCKED&&!erases&&IDLE_OUTPUTS&&!at_center); } }
  counts(); send("DOSA"); CHECK("DOSA blocked after failed PY", STILL&&!relay_on&&has("ERR"));
  reset(); inj_m=0; feed("STOP"); clear_out(); poll_uart(0); CHECK("STOP while idle", has("IDLE")&&STILL);

  { const char *nm[]={"X","Y","Z"}; motor_t *who[]={&X,&Y,&Z};
    for(int i=0;i<3;i++){ char n[90], tag[40];
      reset(); who[i]->forced=0; send("PY"); snprintf(tag,sizeof tag,"%s: ERR ",nm[i]); snprintf(n,sizeof n,"%s switch never triggers: fault named, all halt, DOSA blocked",nm[i]);
      CHECK(n, has(tag)&&(has("TIMEOUT")||has("EMERGENCY LIMIT"))&&who[i]->pulses<=100000&&BLOCKED&&IDLE_OUTPUTS&&!erases);
      reset(); who[i]->forced=1; send("PY"); snprintf(tag,sizeof tag,"%s: SWITCH NOT",nm[i]); snprintf(n,sizeof n,"%s active at start: nothing moves",nm[i]); CHECK(n, has(tag)&&STILL&&BLOCKED);
      reset(); who[i]->stuck=1; send("PY"); snprintf(tag,sizeof tag,"%s: ERR SWITCH ACTIVE AFTER",nm[i]); snprintf(n,sizeof n,"%s does not release on return: bounded",nm[i]);
      CHECK(n, has(tag)&&BLOCKED&&IDLE_OUTPUTS&&!erases); } }
  reset(); Z.rehit_at=100; send("PY"); CHECK("Z trips again during return: abort", has("Z: ERR SWITCH ACTIVE AFTER")&&BLOCKED&&!erases);
  reset(); X.glitch_at=1000; Y.glitch_at=1500; Z.glitch_at=2000; send("PY"); CHECK("one-sample glitches rejected", home_offset==3000&&y_home_offset==9000&&HOMED&&ONE_CONTACT);
  reset(); Y.chatter=60; send("PY"); CHECK("heavy chatter aborts all", has("GLITCHES")&&BLOCKED&&IDLE_OUTPUTS);
  reset(); step_us=5000000; send("PY"); CHECK("stalled time: TIMEOUT", has("TIMEOUT")&&BLOCKED&&IDLE_OUTPUTS);

  reset(); boot_autohome(); CHECK("boot with blank flash: no motion", has("NOT FOUND")&&STILL);
  reset(); flash_fail=1; send("PY"); CHECK("flash write failure reported", has("RAM ONLY"));
  reset(); send("PY"); send("PY"); CHECK("unchanged calibration: no second write", erases==1&&has("NO FLASH WRITE"));
  ram_reset(); counts(); Z.forced=0; boot_autohome(); CHECK("boot homing failure: DOSA not ready", has("STARTUP XYZ HOMING FAILED")&&!relay_on&&!startup_home_ready&&BLOCKED);
  Z.forced=-1; ram_reset(); feed("STOP"); boot_autohome(); CHECK("STOP in boot countdown: no motion", STILL);
  send("CALCLEAR"); ram_reset(); boot_autohome(); CHECK("CALCLEAR", has("NOT FOUND")&&STILL);
  reset(); send("HCAL"); CHECK("HCAL: X only, one contact", has("HCAL READY")&&X.acts==1&&X.pos==3000&&!Y.pulses&&!Z.pulses);
  send("HJOG CW 500\n"); CHECK("HJOG", has("HJOG OK OFFSET 500")); send("HACCEPT"); CHECK("HACCEPT", has("OFFSET 500 ACCEPTED"));
  reset(); send("HSET ZSEEK 399\n"); CHECK("ZSEEK floor", has("ERR RANGE")&&z_seek_us==600);
  real(); send("HSET ZSEEK 500\n"); send("HSET ZRETURN 400\n"); send("PY"); CHECK("faster Z shortens the plan, still calibrates", has("Z=50")&&has("Z=400")&&home_offset==7403&&HOMED&&diff_after("SEEK TIME:")<50&&diff_after("RETURN TIME:")<50&&Z.min_gap>=400);
  real(); send("PY"); printf("---- report at the measured travel (simulated time) ----\n%s",out);
  reset(); send("PING"); CHECK("PING", has("PONG")&&STILL);
  printf("%d/%d passed\n",total-fails,total); return fails!=0; }
