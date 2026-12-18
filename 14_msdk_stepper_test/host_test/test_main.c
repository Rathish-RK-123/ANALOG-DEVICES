/* Host simulation of main.c: motor position, limit switch, UART and TMR0.
 * Software only; it proves nothing about wiring or mechanics. */
#define main fw_main
#include "../main.c"
#undef main
mxc_gpio_regs_t sim_p0, sim_p2; mxc_tmr_regs_t sim_tmr;
static uint64_t now, async_end; static uint32_t out0, out2;
static long pos, sw_at, hyst, xst, yst, zst, relay_on, slow;
static long maxpos; static int glitch_at, glitched, stop_on_hit;
static int pressed, stuck, forced, bounce, chatter, rehit_at;
static char out[40000]; static int olen; static char in[64]; static int ih, it;
static long inj_at; static const char *inj;
static void feed(const char *s){ ih=it=0; while(*s) in[it++]=*s++; }
static unsigned char sim_flash[0x4000]; static int erases, flash_fail;
void MXC_FLC_Read(int a, void *b, int n){ memcpy(b, sim_flash+((uint32_t)a-CAL_FLASH_ADDR), n); }
int MXC_FLC_PageErase(uint32_t a){ if(a!=CAL_FLASH_ADDR) return -1; erases++; memset(sim_flash,0xFF,sizeof sim_flash); return 0; }
int MXC_FLC_Write(uint32_t a, uint32_t n, uint32_t *b){ if(flash_fail) return -1; unsigned char *p=(void*)b; for(uint32_t i=0;i<n;i++) sim_flash[a-CAL_FLASH_ADDR+i]&=p[i]; return 0; }
int MXC_GPIO_Config(const mxc_gpio_cfg_t *c){ c->port->vssel|=c->mask; if(c->pad==MXC_GPIO_PAD_PULL_UP){c->port->inen|=c->mask;c->port->padctrl0|=c->mask;} return 0; }
void MXC_GPIO_OutSet(mxc_gpio_regs_t *p, uint32_t m){ uint32_t *o=p==&sim_p0?&out0:&out2, rise=m&~*o; *o|=m;
  if(p==&sim_p0&&(rise&X_STEP)){ pos+=(((out0&X_DIR)!=0)==X_HOME_CW)?1:-1; /* + = toward switch */ xst++; if(pos>maxpos) maxpos=pos; if(xst==inj_at) feed(inj);
    if(pos>=sw_at) pressed=1; else if(pos<sw_at-hyst&&!stuck) pressed=0; }
  if(p==&sim_p2){ if(rise&Y_STEP) yst++; if(rise&Z_STEP) zst++; if(rise&RELAY_PIN) relay_on++; } }
void MXC_GPIO_OutClr(mxc_gpio_regs_t *p, uint32_t m){ *(p==&sim_p0?&out0:&out2)&=~m; }
uint32_t MXC_GPIO_InGet(mxc_gpio_regs_t *p, uint32_t m){ static unsigned k; (void)p; k++;
  if(forced>=0) return forced?m:0;
  if(bounce&&pos==sw_at-1&&(k&1)) return m;
  if(chatter&&pos>sw_at-chatter&&pos<sw_at) return (k&1)?m:0;
  if(rehit_at&&xst>3400&&pos<=rehit_at&&((out0&X_DIR)!=0)!=X_HOME_CW) return m;
  if(glitch_at&&!glitched&&pos==glitch_at){ glitched=1; return m; }
  if(stop_on_hit&&pressed){ stop_on_hit=0; feed("STOP"); }
  return pressed?m:0; }
int MXC_TMR_Init(mxc_tmr_regs_t *t, mxc_tmr_cfg_t *c, bool p){(void)t;(void)c;(void)p;return 0;}
void MXC_TMR_Start(mxc_tmr_regs_t *t){(void)t;}
uint32_t MXC_TMR_GetCount(mxc_tmr_regs_t *t){(void)t; return (uint32_t)(now*60);}
int MXC_Delay(uint32_t u){ now+=(uint64_t)u*slow; return 0; }
int MXC_DelayAsync(uint32_t u, void *c){(void)c; async_end=now+u; return 0;}
int MXC_DelayCheck(void){ now+=100; return now<async_end?E_BUSY:0; }
void MXC_DelayAbort(void){} void MXC_DelayHandler(void){}
int MXC_UART_Init(int a,int b,int c){(void)a;(void)b;(void)c;return 0;} void MXC_UART_ClearRXFIFO(int u){(void)u;}
int MXC_UART_WriteCharacter(int u,uint8_t c){(void)u; if(olen<(int)sizeof(out)-1) out[olen++]=c; return 0;}
unsigned MXC_UART_GetRXFIFOAvailable(int u){(void)u; return it-ih;}
int MXC_UART_ReadCharacterRaw(int u){(void)u; return ih<it?in[ih++]:-1;}
static void clear_counts(void){ xst=yst=zst=relay_on=0; }
static void reset(void){ memset(sim_flash,0xFF,sizeof sim_flash); erases=flash_fail=0; pos=0; maxpos=0; glitch_at=glitched=stop_on_hit=0; clear_counts(); pressed=stuck=bounce=chatter=rehit_at=0; forced=-1; sw_at=3000; hyst=20; slow=1; inj_at=-1; olen=0; memset(out,0,sizeof out); rxlen=0; rx_overflow=0; at_center=1; home_offset=0; home_offset_ok=0; home_emergency=HOME_EMERGENCY_PULSES; cal_active=0; x_ref_valid=0; x_pos=0; stop_requested=0; home_state=HS_IDLE; home_last=HOME_OK; }
static void send(const char *s){ olen=0; memset(out,0,sizeof out); feed(s); poll_uart(0); }
static int has(const char *s){ return strstr(out,s)!=0; }
static int in_order(const char *const *v){ const char *p=out; for(;*v;v++){ p=strstr(p,*v); if(!p) return 0; p+=strlen(*v);} return 1; }
static int fails, total;
/* Reset or power cycle: RAM is lost, flash and the arm position are not. */
static void power_cycle(long arm){ pos=maxpos=arm; clear_counts(); pressed=(arm>=sw_at); home_offset=0; home_offset_ok=0; home_emergency=HOME_EMERGENCY_PULSES; at_center=1; x_ref_valid=0; x_pos=0; stop_requested=0; home_state=HS_IDLE; home_last=HOME_OK; rxlen=0; inj_at=-1; ih=it=0; olen=0; memset(out,0,sizeof out); }
static void boot(void){ boot_autostart(); }
#define CHECK(n,c) do{ int ok=(c); total++; printf("%s  %s\n",ok?"PASS":"FAIL",n); if(!ok){fails++; printf("pos=%ld x=%ld y=%ld z=%ld relay=%ld\n%s",pos,xst,yst,zst,relay_on,out);} }while(0)
#define ONLY_X (yst==0&&zst==0&&relay_on==0)
int main(void){
  slow=1; forced=-1; limit_gpio_ok=limit_init(); timer_init();
  CHECK("pull-up enabled, TMR0 time base detected", limit_gpio_ok&&timer_hw_ok&&(X_LIMIT_PORT->padctrl0&X_LIMIT_PIN));
  reset(); send("HSTAT"); CHECK("HSTAT released: RAW GPIO=0", has("RAW GPIO=0 SWITCH=RELEASED")&&has("TIMER=TMR0"));
  forced=1; send("HSTAT"); CHECK("HSTAT pressed/open: RAW GPIO=1", has("RAW GPIO=1 SWITCH=ACTIVE"));

  static const char *const order[]={"PY CALIBRATION START","INITIAL SWITCH STATE: RELEASED","X MOVING TOWARDS LIMIT SWITCH","LIMIT SWITCH ACTIVATED","BACKING OFF","SLOW LATCH","CALIBRATED PULSES: 3000","RETURNING TO ORIGINAL POSITION","RETURN COMPLETED","PY CALIBRATION SUCCESS",0};
  reset(); send("PY"); CHECK("PY states print in order", in_order(order));
  CHECK("PY ends at start; only X pulsed; relay off", pos==0&&ONLY_X&&at_center&&home_offset==3000);

  long d[]={70,200,381,382,1000,3000,6800}; long h[]={1,20,200}; int bad=0;
  for(int i=0;i<7;i++) for(int j=0;j<3;j++){ if(h[j]>=d[i]) continue; reset(); sw_at=d[i]; hyst=h[j]; send("PY");
    if(!(has("SUCCESS")&&pos==0&&home_offset==(uint32_t)d[i]&&ONLY_X)){bad++; printf("  d=%ld hyst=%ld pos=%ld\n%s",d[i],h[j],pos,out);} }
  CHECK("return arithmetic: distance/hysteresis cases end at 0", bad==0);

  reset(); bounce=1; send("PY"); CHECK("debounce: single bounce ignored", has("SUCCESS")&&pos==0&&home_offset==3000);
  reset(); chatter=60; send("PY"); CHECK("debounce: heavy chatter aborts", has("TOO MANY SWITCH GLITCHES")&&has("FAILED")&&!home_offset_ok);
  reset(); forced=1; send("PY"); CHECK("already active / disconnected: no motion", has("INITIAL SWITCH STATE: ACTIVE")&&!xst);
  reset(); forced=0; send("PY"); CHECK("never activates: stops at travel limit", has("EMERGENCY LIMIT")&&xst==HOME_EMERGENCY_PULSES&&!home_offset_ok);
  reset(); forced=0; send("HSET EMERG 500\n"); send("PY"); CHECK("restricted travel limit honoured", has("EMERGENCY LIMIT")&&xst==500);
  reset(); stuck=1; send("PY"); CHECK("fails to release on back-off: bounded", has("DID NOT RELEASE")&&xst<=3000+HOME_RELEASE_MAX_PULSES+2);
  reset(); rehit_at=100; send("PY"); CHECK("switch trips during return: abort", has("PY CALIBRATION FAILED")&&!home_offset_ok&&!at_center);
  reset(); forced=0; slow=5; send("PY"); CHECK("stalled stepping: wall-clock TIMEOUT", has("ERR HOME TIMEOUT")&&xst<HOME_EMERGENCY_PULSES);
  reset(); inj_at=500; inj="STOP"; send("PY"); CHECK("STOP during seek", has("STOPPED")&&xst<=501&&!home_offset_ok);
  reset(); inj_at=500; inj="zzSTOP"; send("PY"); CHECK("STOP after stray characters", has("STOPPED")&&xst<=502);
  reset(); inj_at=4500; inj="STOP"; send("PY"); CHECK("STOP during return", has("STOPPED")&&xst<=4501&&!home_offset_ok);
  xst=0; send("DOSA"); CHECK("DOSA blocked after failed PY", !xst&&ONLY_X&&has("ERR"));
  reset(); send("PY\r\n"); CHECK("PY with CR LF runs once", has("SUCCESS")&&!has("ERR COMMAND"));

  reset(); send("PY"); clear_counts(); send("DOSA"); CHECK("DOSA after PY: relay once, ends at start", has("DOSA DONE; AT START")&&relay_on==1&&pos==0&&!has("WARN"));
  clear_counts(); send("SPIRAL"); CHECK("SPIRAL: no relay, ends at start", has("SPIRAL DONE")&&!relay_on&&pos==0);
  reset(); send("HOME"); CHECK("HOME", has("HOME OK; X REFERENCED")&&ONLY_X);
  reset(); send("HCAL"); CHECK("HCAL", has("HCAL READY")&&ONLY_X);
  send(X_HOME_CW?"HJOG CCW 500\n":"HJOG CW 500\n"); CHECK("HJOG", has("HJOG OK OFFSET 500"));
  send("HACCEPT"); CHECK("HACCEPT", has("OFFSET 500 ACCEPTED"));
  send("HSET SPEED 2000\n"); CHECK("HSET", has("OK")); home_seek_us=HOME_SEEK_LOW_US;
  reset(); send("PY"); forced=0; send("HOME"); CHECK("failed HOME clears calibration", has("END=PULSE LIMIT REACHED")&&!home_offset_ok&&!x_ref_valid);
  clear_counts(); send("DOSA"); CHECK("DOSA/SPIRAL blocked after failed HOME", !xst&&ONLY_X&&has("ERR"));
  reset(); sw_at=15000; send("PY"); CHECK("seek runs past old 10305/13740 caps to the switch", has("SUCCESS")&&pos==0&&maxpos==15000&&home_offset==15000&&ONLY_X);
  reset(); send("PY"); pos=-7000; maxpos=-7000; clear_counts(); send("DOSA"); CHECK("DOSA with arm farther than calibrated: homes, returns by offset, runs", has("HOME DISTANCE 10000 CALIBRATED 3000")&&has("DOSA DONE")&&relay_on==1&&maxpos>=3000&&pos==0);
  reset(); send("PY"); forced=0; clear_counts(); send("DOSA"); CHECK("missing switch in DOSA: emergency fault, no cycle", has("EMERGENCY LIMIT")&&xst==HOME_EMERGENCY_PULSES&&!relay_on&&!yst&&!zst&&!x_ref_valid&&!at_center&&!home_offset_ok);
  reset(); sw_at=18000; inj_at=15000; inj="STOP"; send("PY"); CHECK("STOP deep into continuous seek", has("STOPPED")&&xst<=15001&&!x_ref_valid);
  reset(); send("PY"); CHECK("seek is CCW with move report", has("HOMING X: SEEK CCW")&&has("DIR=CCW PULSES=3000/20610 RAW=1 SWITCH=ACTIVE END=SWITCH EVENT"));
  reset(); sw_at=500; for(int i=0;i<4 && !has("ERR");i++) send("MOVE X CCW 200 3000\n"); CHECK("jog toward switch is stopped by guard", pos>=500&&pos<=504);
  reset(); send("PY"); CHECK("seek and latch: no pulse past first active sample", has("SUCCESS")&&maxpos==3000);
  CHECK("PY prints CW back-off, CCW latch", has("BACKING OFF CW")&&has("SLOW LATCH CCW"));
  reset(); sw_at=8000; send("PY"); CHECK("switch-triggered seek reaches 8000", has("SUCCESS")&&pos==0&&maxpos==8000);
  reset(); glitch_at=1000; send("PY"); send("HSTAT"); CHECK("one-sample glitch rejected, homing continues to real switch", home_offset==3000&&maxpos==3000&&has("GLITCH=1 "));
  reset(); stop_on_hit=1; send("PY"); CHECK("STOP during stationary confirm", has("END=STOP COMMAND")&&maxpos==3000&&!home_offset_ok);
  reset(); send("HSET EMERG 27481\n"); CHECK("HSET EMERG above one revolution rejected", has("ERR RANGE")&&home_emergency==20610);
  send("HSTAT"); CHECK("HSTAT reports emergency limit", has("EMERG=20610 "));
  reset(); send("PY"); forced=0; send("SPIRAL"); CHECK("SPIRAL not started when its homing fails", has("HOMING FAILED")&&!has("SPIRAL SPREADING")&&!home_offset_ok&&ONLY_X);
  reset(); send("HSTAT"); CHECK("homing speeds: +20% defaults", has("SEEK_US=1248 LATCH_US=2498")&&HOME_RETURN_LOW_US==832);
  reset(); power_cycle(0); boot(); CHECK("boot, blank flash: no motion, asks for PY", has("CALIBRATION STORAGE: NOT FOUND")&&has("RUN PY FOR INITIAL CALIBRATION")&&!xst&&ONLY_X);
  reset(); send("PY"); CHECK("PY saves the calibration", has("CALIBRATION SAVED TO FLASH AND VERIFIED")&&erases==1);
  send("PY"); CHECK("same value: no second flash write", has("NO FLASH WRITE")&&erases==1);
  static const char *const boot_order[]={"CALIBRATION STORAGE: VALID","SAVED X OFFSET: 3000","AUTOMATIC HOMING STARTED","LIMIT SWITCH ACTIVATED","BACKOFF COMPLETED","SLOW LATCH COMPLETED","RETURNING TO CALIBRATED POSITION","X HOME SUCCESS","AUTOMATIC DOSA STARTED","DISPENSING","DOSA DONE; AT START",0};
  power_cycle(-4000); boot(); CHECK("after power cycle: home, return, then DOSA once", in_order(boot_order)&&relay_on==1&&pos==0&&maxpos==3000&&erases==1&&!has("WARN"));
  send("HSTAT"); CHECK("HSTAT shows stored calibration", has("STORE=VALID SAVED_OFFSET=3000 ADDR=0x102FC000"));
  forced=0; send("PY"); power_cycle(0); forced=-1; boot(); CHECK("failed PY does not overwrite the record", has("SAVED X OFFSET: 3000")&&erases==1);
  power_cycle(0); forced=0; boot(); CHECK("boot, switch never detected: no DOSA", has("EMERGENCY LIMIT")&&has("AUTOMATIC DOSA NOT STARTED")&&!relay_on&&!yst&&!zst&&xst==HOME_EMERGENCY_PULSES);
  forced=-1; power_cycle(-4000); rehit_at=100; boot(); CHECK("boot, return fails: no DOSA", has("AUTOMATIC DOSA NOT STARTED")&&!relay_on&&!yst&&!zst); rehit_at=0;
  power_cycle(0); feed("STOP"); boot(); CHECK("STOP in boot countdown: no motion", has("AUTOMATIC DOSA NOT STARTED")&&!xst&&!relay_on);
  power_cycle(-4000); inj_at=500; inj="STOP"; boot(); CHECK("STOP during boot homing: no DOSA", has("AUTOMATIC DOSA NOT STARTED")&&xst<=501&&!relay_on);
  sim_flash[8]^=1; power_cycle(0); boot(); CHECK("corrupt record: CRC rejected, no motion", has("INVALID (CRC)")&&!xst&&!home_offset_ok);
  { uint32_t r[4]={CAL_MAGIC,2,3000,0}; r[3]=crc32(r,12); memcpy(sim_flash,r,16); } power_cycle(0); boot(); CHECK("unknown version rejected", has("INVALID (VERSION)")&&!xst);
  reset(); send("PY"); send("CALCLEAR"); power_cycle(0); boot(); CHECK("CALCLEAR disables automatic start", has("NOT FOUND")&&!xst);
  reset(); flash_fail=1; send("PY"); CHECK("flash write failure is reported", has("ERR CALIBRATION SAVE FAILED"));
  power_cycle(0); boot(); CHECK("...and leaves no usable record", has("NOT FOUND")&&!xst);
  reset(); send("PING"); CHECK("PING", has("PONG")&&!xst);
  send("STATUS"); CHECK("STATUS", has("READY")&&!xst);
  printf("%d/%d passed\n",total-fails,total); return fails!=0; }
