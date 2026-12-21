#include "../js.h"
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
u8 *js_host_mem;
void rtc_read(struct datetime *t){ time_t x=getenv("JST_VCLOCK")?1765400000:time(0); struct tm *m=gmtime(&x); t->sec=m->tm_sec;t->min=m->tm_min;t->hour=m->tm_hour;t->day=m->tm_mday;t->month=m->tm_mon+1;t->year=m->tm_year+1900; }
u32 timer_ticks(void){ if (getenv("JST_VCLOCK")) { static u32 t; static int c; if (++c % 64 == 0) t++; return t; } struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec*100+ts.tv_nsec/10000000; }
void js_trace(const char *s){ printf("%s\n", s); }
int js_log_on;
#ifndef PAGE_MAX
#define PAGE_MAX 262144
#endif
static char page[PAGE_MAX+16];
int main(int argc, char **argv){
  js_host_mem = mmap((void *)0x300000000ul, HOST_AST + HOST_HEAP + HOST_HEAP / 64 + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
  for(int i=1;i<argc;i++){
    if(!strncmp(argv[i],"click:",6)){ char nav[400]={0}; char on[32]; snprintf(on,32,"rjs(%s)",argv[i]+6); int r=ext2_op(2,0,nav,on); printf("== click %s -> %d nav=%s\n", argv[i]+6, r, nav); if(r&1) printf("%s\n", page); continue; }
    if(!strncmp(argv[i],"press:",6)){ extern int js_press(struct jobj*); extern struct jobj *js_find_named(const char*); struct jobj *o=js_find_named(argv[i]+6); printf("== press %s found=%d\n", argv[i]+6, o!=0); if(o){ extern int js_dom_render(char*,int); js_press(o); js_microtasks(); js_dom_render(page, PAGE_MAX); printf("%s\n", page);} continue; }
    if(!strncmp(argv[i],"eval:",5)){ int l=strlen(argv[i]+5); char *src=js_ast_alloc(l+1); memcpy(src,argv[i]+5,l+1); js_eval_src(src,l,"eval-arg"); js_microtasks(); continue; }
    if(!strcmp(argv[i],"tick")){ char nav[400]={0}; int r=ext2_op(3,0,nav,0); { extern unsigned js_heap_used; extern void js_gc(void); if(getenv("JST_GCT")){ js_gc(); { extern unsigned long js_ast_used(void); printf("== live %u KB, ast %lu KB\n", js_heap_used>>10, js_ast_used()>>10); } extern void js_census(void); js_census(); extern void js_dom_census(void); js_dom_census();} } printf("== tick -> %d\n", r); if(r&1) printf("%s\n", page); continue; }
    if(!strncmp(argv[i],"wait:",5)){ usleep(atoi(argv[i]+5)*1000); continue; }
    FILE *f=fopen(argv[i],"rb"); if(!f) continue; static char buf[1<<24]; int n=fread(buf,1,sizeof buf,f); fclose(f);
    int l = strlen(argv[i]);
    if (l>5 && !strcmp(argv[i]+l-5,".html")) {
      memcpy(page, buf, n); page[n]=0;
      int m = ext2_op(1, n, page, getenv("JST_URL") ? getenv("JST_URL") : "http://127.0.0.1:8000/jstest/index.html");
      { extern unsigned long js_ast_used(void), js_heap_top(void); extern u32 js_heap_used; extern unsigned long js_dbg_re_bytes, js_dbg_re_n, js_dbg_nodes, js_dbg_perm_n, js_dbg_perm_b; { extern int js_dbg_natoms(void); printf("== atoms %d\n", js_dbg_natoms()); } printf("== nodes %lu (%lu KB), regex %lu (%lu KB)\n", js_dbg_nodes, js_dbg_nodes * sizeof(struct node) / 1024, js_dbg_re_n, js_dbg_re_bytes / 1024); printf("== mem: ast %lu KB, heap top %lu KB, live %u KB\n", js_ast_used()/1024, js_heap_top()/1024, js_heap_used/1024); }
      printf("== page %d -> %d\n%s\n", n, m, page);
      continue;
    }
    js_page_start();
    if(!js_ok){ printf("init failed: %s\n", js_err); return 1; }
    char *src = js_ast_alloc(n+1); memcpy(src,buf,n);
    js_eval_src(src,n,argv[i]);
    for(int k=0;k<500 && js_timers_pending();k++){ js_timers_run(1); js_microtasks(); }
  }
  return 0;
}
unsigned long js_dbg_re_bytes, js_dbg_re_n, js_dbg_nodes, js_dbg_perm_n, js_dbg_perm_b;
