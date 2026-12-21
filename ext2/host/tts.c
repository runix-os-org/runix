#include "../js.h"
u8 *js_host_mem; int js_log_on;
static u8 saved[1<<20]; static int savedn;
int wav_mem(const u8 *d, int n){ memcpy(saved,d,n); savedn=n; return 1; }
u32 gfx_rgb(u16 c){return c;} u16 rgb_color(int r,int g,int b){return 0;} void desk_redraw(void){}
int code_to_cp(int c){return c;}
int x2_op(int,int,char*,const char*);
int main(int argc,char**argv){ x2_op(100, 0, argv[1], 0); FILE*f=fopen(argv[2],"wb"); fwrite(saved,1,savedn,f); fclose(f); printf("%d bytes\n", savedn); }
void js_trace(const char *s){}
void rtc_read(struct datetime *t){ memset(t,0,sizeof *t); t->year=2026; t->month=1; t->day=1; }
u32 timer_ticks(void){ return 0; }
