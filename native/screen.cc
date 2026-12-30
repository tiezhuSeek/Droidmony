// The Android side of the display: gives HarmonyOS memory that Android's compositor can show, and hands the finished pictures to it (SurfaceControl), so nothing
// is copied between render_service and the screen. Built without the NDK: the few functions of the public libraries are declared here.
#include "disp.h"
#include "rotation.h"
#include "vib.h"
#include "cadence.h"
#define J extern "C" __attribute__((visibility("default")))
extern "C" {
void*dlopen(const char*,int); void*dlsym(void*,const char*);char*dlerror();
typedef __SIZE_TYPE__ size_t; typedef long ssize_t; struct iovec{ void*b; size_t n; }; struct msghdr{ void*name; u32 namelen; iovec*iov; size_t iovlen; void*control; size_t controllen; int flags; }; struct pollfd{ int fd; short ev,rev; };
int socket(int,int,int); int bind(int,const void*,u32); int listen(int,int); int accept4(int,void*,u32*,int); ssize_t sendmsg(int,const msghdr*,int); ssize_t recvmsg(int,msghdr*,int); int poll(pollfd*,unsigned long,int); int close(int); int dup(int); int fstat(int,void*); int getsockopt(int,int,int,void*,u32*); u32 getuid(); int usleep(u32); int fcntl(int,int,...); ssize_t readlink(const char*,char*,size_t); int access(const char*,int); int snprintf(char*,size_t,const char*,...); int memcmp(const void*,const void*,size_t); int eventfd(u32,int); ssize_t read(int,void*,size_t); ssize_t write(int,const void*,size_t); int memfd_create(const char*,unsigned); int ftruncate(int,long); void*mmap(void*,size_t,int,int,int,long); int munmap(void*,size_t); long syscall(long,...); struct timespec{ long s,n; }; int clock_gettime(int,timespec*);
void*memset(void*,int,size_t); void*memcpy(void*,const void*,size_t); size_t strlen(const char*); int*__errno(); int pthread_create(long*,const void*,void*(*)(void*),void*); int pthread_detach(long); int __android_log_print(int,const char*,const char*,...);
struct AHB; struct AHBDesc{ u32 w,h,layers,format; u64 usage; u32 stride,r0; u64 r1; }; struct NH{ int version,numFds,numInts,data[]; };
int AHardwareBuffer_allocate(const AHBDesc*,AHB**); void AHardwareBuffer_describe(const AHB*,AHBDesc*); void AHardwareBuffer_release(AHB*); const NH*AHardwareBuffer_getNativeHandle(const AHB*);
struct Win; struct SC; struct Tx; struct Stats; Win*ANativeWindow_fromSurface(void*env,void*surface); void ANativeWindow_release(Win*);
SC*ASurfaceControl_createFromWindow(Win*,const char*); SC*ASurfaceControl_create(SC*,const char*); void ASurfaceControl_acquire(SC*); void ASurfaceControl_release(SC*); Tx*ASurfaceTransaction_create(); void ASurfaceTransaction_delete(Tx*); void ASurfaceTransaction_apply(Tx*);
void ASurfaceTransaction_setBuffer(Tx*,SC*,AHB*,int fence); void ASurfaceTransaction_setVisibility(Tx*,SC*,signed char); void ASurfaceTransaction_setDesiredPresentTime(Tx*,long); void ASurfaceTransaction_setZOrder(Tx*,SC*,int); void ASurfaceTransaction_setGeometry(Tx*,SC*,const ARect&src,const ARect&dst,int tr); void ASurfaceTransaction_setBufferAlpha(Tx*,SC*,float); void ASurfaceTransaction_setBufferTransparency(Tx*,SC*,signed char); void ASurfaceTransaction_setColor(Tx*,SC*,float,float,float,float,int); void ASurfaceTransaction_setOnComplete(Tx*,void*,void(*)(void*,Stats*)); void ASurfaceTransaction_setFrameRate(Tx*,SC*,float,signed char); void ASurfaceTransaction_reparent(Tx*,SC*,SC*);
void ASurfaceTransaction_setCrop(Tx*,SC*,const ARect&);
int AHardwareBuffer_lock(AHB*,u64 usage,int fence,const ARect*,void**); int AHardwareBuffer_unlock(AHB*,int*fence);
int ASurfaceTransactionStats_getPreviousReleaseFenceFd(Stats*,SC*); struct AA; struct AAB; int AAudio_createStreamBuilder(AAB**); void AAudioStreamBuilder_setFormat(AAB*,int); void AAudioStreamBuilder_setSampleRate(AAB*,int); void AAudioStreamBuilder_setChannelCount(AAB*,int); void AAudioStreamBuilder_setDirection(AAB*,int); void AAudioStreamBuilder_setInputPreset(AAB*,int); void AAudioStreamBuilder_setDataCallback(AAB*,int(*)(AA*,void*,void*,int),void*); void AAudioStreamBuilder_setErrorCallback(AAB*,void(*)(AA*,void*,int),void*); int AAudioStreamBuilder_openStream(AAB*,AA**); int AAudioStreamBuilder_delete(AAB*); void AAudioStreamBuilder_setPerformanceMode(AAB*,int);
int AAudioStream_requestStart(AA*); int AAudioStream_close(AA*); int AAudioStream_getBufferSizeInFrames(AA*); int AAudioStream_setBufferSizeInFrames(AA*,int); int AAudioStream_getFramesPerBurst(AA*); int AAudioStream_getXRunCount(AA*); int AAudioStream_getPerformanceMode(AA*); long AAudioStream_getFramesWritten(AA*); int AAudioStream_getTimestamp(AA*,int,long*,long*); const char*AAudio_convertResultToText(int); int AAudioStream_getChannelCount(AA*); int AAudioStream_getSampleRate(AA*); int AAudioStream_getFormat(AA*);
void*AChoreographer_getInstance(); void AChoreographer_postFrameCallback64(void*,void(*)(u64,void*),void*); void*ALooper_prepare(int); int ALooper_pollOnce(int,int*,int*,void**); int ALooper_addFd(void*,int,int,int,int(*)(int,int,void*),void*); }
#define LOG(...) __android_log_print(4,"msh",__VA_ARGS__)
struct Lk{ u32 v=0; void lock(){ while(__atomic_exchange_n(&v,1,__ATOMIC_ACQUIRE))usleep(20); } void unlock(){ __atomic_store_n(&v,0,__ATOMIC_RELEASE); } };
struct Buf{ u64 ino; AHB*b; u32 w,h; int pins; bool dead; Buf*next; }; static Buf*bufs[256]; static Lk bl; static u32 nbuf;
static Buf*buf_get(u64 ino,int pin){ bl.lock(); Buf*b=bufs[ino&255]; while(b&&b->ino!=ino)b=b->next; if(b)b->pins+=pin; bl.unlock(); return b; }
static void buf_drop(u64 ino,int pin,bool dead){ bl.lock(); for(Buf**p=&bufs[ino&255];*p;p=&(*p)->next)if((*p)->ino==ino){ Buf*b=*p; b->pins-=pin; b->dead|=dead; if(b->dead&&b->pins<=0){ *p=b->next; nbuf--; bl.unlock(); AHardwareBuffer_release(b->b); delete b; return; } break; } bl.unlock(); }
void*operator new(size_t n){ extern void*malloc_(size_t)__asm__("malloc"); void*p=malloc_(n); memset(p,0,n); return p; } void operator delete(void*p)noexcept{ extern void free_(void*)__asm__("free"); free_(p); } void operator delete(void*p,size_t)noexcept{ operator delete(p); }
static bool put(int s,const DMsg&m,size_t n,int fd,int how=0x4000){ iovec v={(void*)&m,n}; struct{ u64 len; int level,type; int fd,pad; }c={20,1,1,fd,0}; msghdr h; memset(&h,0,sizeof h); h.iov=&v; h.iovlen=1; if(fd>=0){ h.control=&c; h.controllen=sizeof c; } return sendmsg(s,&h,how)==(ssize_t)n; }
static int get(int s,DMsg&m,int*fds,int cap){ iovec v={&m,sizeof m}; alignas(8) u8 c[128]; msghdr h; memset(&h,0,sizeof h); h.iov=&v; h.iovlen=1; h.control=c; h.controllen=sizeof c; ssize_t r=recvmsg(s,&h,0x40000000); if(r<(ssize_t)D_HEAD)return -1; int n=0; if(h.controllen>=16){ u64 len; memcpy(&len,c,8); int k=(int)(len-16)/4; for(int i=0;i<k;i++){ int f; memcpy(&f,c+16+4*i,4); if(n<cap)fds[n++]=f; else close(f); } } return n; }
// ---- the screen ----
static SC*root,*sc[D_MAXL]; static Win*cur_win; static u64 onsc[D_MAXL]; static bool shown[D_MAXL]; static Lk sl; static int W,H,HZ=120,DPI=400; static int comp=-1; static u64 comp_epoch,last_done,frames,pulse; /* pulse: when the last picture came and which it was, in one number (Rate.kt) */ static bool visible; static Lk cl;
static void tell(u32 type,u64 seq,u64 epoch=0,int fd=-1){ cl.lock(); if(comp>=0&&(!epoch||epoch==comp_epoch)){ DMsg m; memset(&m,0,D_HEAD); m.type=type; m.seq=seq; put(comp,m,D_HEAD,fd,type==D_VSYNC?0x4040:0x4000); } cl.unlock(); if(fd>=0)close(fd); } // a beat that finds no room is dropped, nothing may wait behind it
// What the panel shows (its layers with their buffers) can be held, to make a small picture of it: when HarmonyOS' screen is left, sent to sleep or switched off. Nothing of it runs for each picture but the copy of the list.
// Android 14 on: a picture whose white is brighter than an ordinary white
static void(*bright)(Tx*,SC*,float,float); static void(*space)(Tx*,SC*,int); static float over[D_MAXL];
static void light(Tx*t,SC*s,u32 i,float o){ if(o<1)o=1; if(o==over[i])return; static bool looked; if(!looked){ looked=true; if(void*l=dlopen("libandroid.so",2)){ bright=(decltype(bright))dlsym(l,"ASurfaceTransaction_setExtendedRangeBrightness"); space=(decltype(space))dlsym(l,"ASurfaceTransaction_setBufferDataSpace"); } LOG("brighter than white: %s",bright&&space?"possible":"not with this Android"); }
  if(!bright||!space)return; if((o>1)!=(over[i]>1)){ static int said; if(said++<20)LOG("layer %u: HDR %s",i,o>1?"on":"off"); } over[i]=o; space(t,s,o>1?0x18810000:0); bright(t,s,o,o); } // 0x18810000: sRGB that may go beyond its white
struct Held{ u32 n; int w,h; DLayer l[D_MAXL]; }; static DLayer now_l[D_MAXL]; static u32 now_n; static Held*slept; static int pace;
static Held*hold(){ sl.lock(); Held*q=nullptr; if(now_n){ q=new Held; q->w=W; q->h=H; for(u32 i=0;i<now_n;i++){ DLayer&d=now_l[i]; if(!(d.flags&1)&&!buf_get(d.ino,1))continue; q->l[q->n++]=d; } } sl.unlock(); return q; }
static void let_go(Held*q){ if(!q)return; for(u32 i=0;i<q->n;i++)if(!(q->l[i].flags&1))buf_drop(q->l[i].ino,1,false); delete q; }
static void paint(Held*q,u32*out,int w,int h){ for(u32 i=0;i<q->n;i++){ DLayer&d=q->l[i]; if(d.dst[2]<=0||d.dst[3]<=0)continue; Buf*b=d.flags&1?nullptr:buf_get(d.ino,0); AHBDesc a; void*mem=nullptr; if(!(d.flags&1)){ if(!b)continue; AHardwareBuffer_describe(b->b,&a); if((a.format!=1&&a.format!=2&&a.format!=0x2b)||AHardwareBuffer_lock(b->b,2,-1,nullptr,&mem)){ static int said; if(said++<5)LOG("picture: a layer of format %u is left out",a.format); continue; } }
  float kx=(float)q->w/(float)w,ky=(float)q->h/(float)h,dw=(float)d.dst[2],dh=(float)d.dst[3]; int turn=(int)(d.flags>>2&3); for(int y=0;y<h;y++){ float py=((float)y+.5f)*ky-(float)d.dst[1]; if(py<0||py>=(float)d.dst[3])continue; for(int x=0;x<w;x++){ float px=((float)x+.5f)*kx-(float)d.dst[0]; if(px<0||px>=(float)d.dst[2])continue; u32 c[4]={d.color&255,d.color>>8&255,d.color>>16&255,255};
      if(mem){ u32 s[4]={}; for(int j=0;j<9;j++){ float u=(px+(float)(j%3-1)*kx/3)/dw,v0=(py+(float)(j/3-1)*ky/3)/dh; unturn(turn,u,v0); int ux=d.crop[0]+(int)(u*(float)d.crop[2]),uy=d.crop[1]+(int)(v0*(float)d.crop[3]); if(ux<0)ux=0; if(uy<0)uy=0; if(ux>=(int)a.stride)ux=(int)a.stride-1; if(uy>=(int)a.h)uy=(int)a.h-1; u32 v=((u32*)mem)[(size_t)uy*a.stride+(size_t)ux]; if(a.format==0x2b){ s[0]+=v>>2&255; s[1]+=v>>12&255; s[2]+=v>>22&255; s[3]+=(v>>30)*85; } else { s[0]+=v&255; s[1]+=v>>8&255; s[2]+=v>>16&255; s[3]+=v>>24; } } for(int k=0;k<4;k++)c[k]=s[k]/9; if(d.flags&2||a.format==2)c[3]=255; }
      u32 al=(u32)(d.alpha*256),o=out[y*w+x],left=256-(c[3]*al>>8)*256/255,r=0; for(int k=0;k<3;k++){ u32 was=o>>(16-8*k)&255,v=(c[k]*(d.flags&1?c[3]*al/255:al)+was*left)>>8; r|=(v>255?255:v)<<(16-8*k); } out[y*w+x]=r|0xff000000; } } if(mem)AHardwareBuffer_unlock(b->b,nullptr); } }
struct Flight{ u64 seq,epoch; bool strict; DTimeline*timeline; int n; struct{ SC*s; u64 old; }l[D_MAXL]; };
static void complete(void*p,Stats*st){ Flight*f=(Flight*)p; bool released=true; for(int i=0;i<f->n;i++){ int fd=ASurfaceTransactionStats_getPreviousReleaseFenceFd(st,f->l[i].s); ASurfaceControl_release(f->l[i].s); if(fd>=0){ pollfd q={fd,1,0}; int res; do res=poll(&q,1,f->strict?1000:100); while(res<0&&*__errno()==4); if(f->strict&&(res!=1||!(q.rev&1)||(q.rev&0x38)))released=false; close(fd); } if(f->l[i].old)buf_drop(f->l[i].old,1,false); } if(f->timeline)released=f->timeline->release(f->timeline,f->seq,released); if(!released)LOG("release fence failed on frame %llu",(unsigned long long)f->seq); tell(released?D_DONE:D_FAILED,f->seq,f->epoch); delete f; }
// Every picture gets a refresh of the panel of its own.
static u64 beat_at,beat_len=8333333,slot;
static msh_display::DisplayQueue displayQueue;
static void(*set_backpressure)(Tx*,SC*,bool);
static bool backpressure_supported(){ static int ok=-1; if(ok<0){ void*l=dlopen("libandroid.so",2); set_backpressure=l?(decltype(set_backpressure))dlsym(l,"ASurfaceTransaction_setEnableBackPressure"):nullptr; ok=set_backpressure!=nullptr; } return ok; }
static u64 next_slot(bool async,u64*wait_ns){ timespec x; clock_gettime(1,&x); u64 now=(u64)x.s*1000000000+(u64)x.n,l=__atomic_load_n(&beat_len,__ATOMIC_RELAXED),b=__atomic_load_n(&beat_at,__ATOMIC_RELAXED); auto s=msh_display::schedule(now,b,l,slot,pace?pace:HZ,async); if(s.target)slot=s.target; if(wait_ns)*wait_ns=s.wait; return s.desired; }
static Viewport viewport;
static bool layer(Tx*t,u32 i,const DLayer&d,int*fence){
  SC*s=sc[i]; ARect dst=viewport.place({d.dst[0],d.dst[1],d.dst[0]+d.dst[2],d.dst[1]+d.dst[3]});
  if(!s||dst.l>=dst.r||dst.t>=dst.b)return false;
  Buf*b=d.flags&1?nullptr:buf_get(d.ino,1); if(!b&&!(d.flags&1)){ static int said; if(said++<10)LOG("unknown buffer %llu",(unsigned long long)d.ino); return false; }
  ASurfaceTransaction_setZOrder(t,s,(int)i+1); if(!shown[i]){ ASurfaceTransaction_setVisibility(t,s,1); shown[i]=true; ASurfaceTransaction_setFrameRate(t,s,(float)(pace?pace:HZ),0); }
  if(b){
    ARect src={d.crop[0],d.crop[1],d.crop[0]+d.crop[2],d.crop[1]+d.crop[3]};
    if(!onsc[i]){ ASurfaceTransaction_setCrop(t,s,{}); ASurfaceTransaction_setColor(t,s,0,0,0,0,0); }
    ASurfaceTransaction_setBuffer(t,s,b->b,fence?*fence:-1); if(fence)*fence=-1;
    ASurfaceTransaction_setGeometry(t,s,src,dst,viewport.turned(d.flags>>2&3)); ASurfaceTransaction_setBufferTransparency(t,s,d.flags&2?2:1); ASurfaceTransaction_setBufferAlpha(t,s,d.alpha); light(t,s,i,d.over); onsc[i]=d.ino;
  } else {
    // A colour has no buffer to bound it, so give it its own crop.
    ARect bounds={0,0,dst.r-dst.l,dst.b-dst.t};
    ASurfaceTransaction_setBuffer(t,s,nullptr,-1); ASurfaceTransaction_setGeometry(t,s,bounds,dst,0); ASurfaceTransaction_setCrop(t,s,bounds); ASurfaceTransaction_setBufferAlpha(t,s,1);
    ASurfaceTransaction_setColor(t,s,(d.color&255)/255.f,(d.color>>8&255)/255.f,(d.color>>16&255)/255.f,d.alpha,0); onsc[i]=0;
  }
  return true;
}
static void*(*hint_mgr)(); static void*(*hint_create)(void*,const int*,size_t,long);
static int(*hint_report)(void*,long); static int(*hint_update)(void*,long);
static int(*hint_set_threads)(void*,const int*,size_t); static void(*hint_close)(void*);
static int beat_tid, serve_tid; static u64 frame_vsync;
static Lk adpf_lk; static int adpf_extra[8]; static u32 adpf_extra_n, adpf_gen;
static bool is_g3(){ static int k=-1; if(k<0)k=(access("/sys/devices/system/cpu/cpu8",0)==0&&access("/sys/devices/system/cpu/cpu9",0)!=0)?1:0; return k==1; }
static bool str_eq(const char*a,const char*b){ while(*a&&*a==*b){ a++; b++; } return *a==*b; }
static int parse_u32(const char*s){ if(!s||!s[0])return 0; u32 v=0; for(;*s;s++){ if(*s<'0'||*s>'9')return 0; v=v*10+(u32)(*s-'0'); } return (int)v; }
static int read_comm(const char*p,char*o,int cap){ int fd=(int)syscall(56,-100,p,02000000,0); if(fd<0)return -1; ssize_t n=syscall(63,fd,o,(size_t)(cap-1)); syscall(57,fd); if(n<=0)return -1; while(n>0&&(o[n-1]=='\n'||o[n-1]==0))n--; o[n]=0; return (int)n; }
struct DirEnt{ u64 ino; long off; unsigned short reclen; u8 type; char name[]; };
static void pin_proc_tasks(int pid,u64 mask,bool demote,bool want_rs,int*out_tids,u32&out_n){
  char dir[48]; snprintf(dir,sizeof dir,"/proc/%d/task",pid);
  int dfd=(int)syscall(56,-100,dir,02000000,0); if(dfd<0)return;
  alignas(8) u8 buf[2048];
  for(;;){
    long nr=syscall(61,dfd,buf,sizeof buf); if(nr<=0)break;
    for(long pos=0;pos<nr;){
      DirEnt*d=(DirEnt*)(buf+pos); pos+=d->reclen;
      int tid=parse_u32(d->name); if(tid<=0)continue;
      syscall(122,tid,8,&mask);
      if(demote)syscall(140,0,tid,5);
      if(want_rs&&out_n<8){
        if(tid==pid)out_tids[out_n++]=tid;
        else{ char tp[64],tn[32]; snprintf(tp,sizeof tp,"/proc/%d/task/%d/comm",pid,tid); if(read_comm(tp,tn,sizeof tn)>0&&str_eq(tn,"RSUniRenderThre"))out_tids[out_n++]=tid; }
      }
    }
  }
  syscall(57,dfd);
}
static u32 repin_busy;
static void repin_once(){
  if(!is_g3())return;
  if(__atomic_exchange_n(&repin_busy,1,__ATOMIC_ACQ_REL))return;
  u64 io_mask=0x030ull;
  int bt=__atomic_load_n(&beat_tid,__ATOMIC_ACQUIRE), st=__atomic_load_n(&serve_tid,__ATOMIC_ACQUIRE);
  if(bt>0)syscall(122,bt,8,&io_mask);
  if(st>0)syscall(122,st,8,&io_mask);
  u32 my_uid=getuid(); int extra[8]; u32 en=0, n_ui=0, n_vk=0, n_bg=0;
  int pfd=(int)syscall(56,-100,"/proc",02000000,0);
  if(pfd>=0){
    alignas(8) u8 buf[4096];
    for(;;){
      long nr=syscall(61,pfd,buf,sizeof buf); if(nr<=0)break;
      for(long pos=0;pos<nr;){
        DirEnt*d=(DirEnt*)(buf+pos); pos+=d->reclen;
        int pid=parse_u32(d->name); if(pid<=0)continue;
        u32 sb[32]; if(syscall(79,pfd,d->name,sb,0)!=0||sb[6]!=my_uid)continue;
        char cp[48],cn[32]; snprintf(cp,sizeof cp,"/proc/%d/comm",pid);
        if(read_comm(cp,cn,sizeof cn)<=0)continue;
        if(str_eq(cn,"render_service")){ pin_proc_tasks(pid,0x1c0ull,false,true,extra,en); n_ui++; }
        else if(str_eq(cn,"ohos.sceneboard")||str_eq(cn,"wei.hmos.camera")){ pin_proc_tasks(pid,0x1c0ull,false,false,extra,en); if(str_eq(cn,"ohos.sceneboard")&&en<8)extra[en++]=pid; n_ui++; }
        else if(str_eq(cn,"AndroidVk")||str_eq(cn,"composer_host")){ pin_proc_tasks(pid,0x030ull,false,false,extra,en); n_vk++; }
        else if(str_eq(cn,"hiview")){ pin_proc_tasks(pid,0x00full,true,false,extra,en); n_bg++; }
        else if(str_eq(cn,"hilogd")||str_eq(cn,"faultloggerd")||str_eq(cn,"hiprofilerd")||str_eq(cn,"hiprofiler_daem")||str_eq(cn,"bgtaskmgr_servi")||str_eq(cn,"hmos.clouddrive")||str_eq(cn,"cloudkit_servic")||str_eq(cn,"cloudfileservic")||str_eq(cn,"edialibrarydata")){ pin_proc_tasks(pid,0x00full,false,false,extra,en); n_bg++; }
      }
    }
    syscall(57,pfd);
  }
  adpf_lk.lock(); adpf_extra_n=en; for(u32 i=0;i<en;i++)adpf_extra[i]=extra[i]; __atomic_add_fetch(&adpf_gen,1,__ATOMIC_RELEASE); adpf_lk.unlock();
  LOG("repin G3: ui=%u vk=%u bg=%u adpf_extra=%u",n_ui,n_vk,n_bg,en);
  __atomic_store_n(&repin_busy,0,__ATOMIC_RELEASE);
}
static void*repin_worker(void*arg){
  u32 delay_ms=(u32)(long)arg;
  if(delay_ms)usleep(delay_ms*1000u);
  repin_once();
  return nullptr;
}
static void trigger_repin(u32 delay_ms){
  if(!is_g3())return;
  long t;
  if(pthread_create(&t,nullptr,repin_worker,(void*)(long)delay_ms)==0)pthread_detach(t);
}
static bool hint_load(){
  static int ok=-1;
  if(ok<0){
    if(void*l=dlopen("libandroid.so",2)){
      hint_mgr=(decltype(hint_mgr))dlsym(l,"APerformanceHint_getManager");
      hint_create=(decltype(hint_create))dlsym(l,"APerformanceHint_createSession");
      hint_report=(decltype(hint_report))dlsym(l,"APerformanceHint_reportActualWorkDuration");
      hint_update=(decltype(hint_update))dlsym(l,"APerformanceHint_updateTargetWorkDuration");
      hint_set_threads=(decltype(hint_set_threads))dlsym(l,"APerformanceHint_setThreads");
      hint_close=(decltype(hint_close))dlsym(l,"APerformanceHint_closeSession");
    }
    ok=hint_mgr&&hint_create&&hint_report&&hint_close?1:0;
    LOG("ADPF hint: %s",ok?"ready":"not available");
  }
  return ok==1;
}
static int beat_wake_fd=-1; static u32 vsync_wanted=1, beat_paused=0; static u64 last_show_ns=0;
static void beat_kick(){
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  if(__atomic_load_n(&beat_paused,__ATOMIC_ACQUIRE)&&beat_wake_fd>=0){ u64 o=1; write(beat_wake_fd,&o,8); }
}
// The picture goes to Android only when the GPU has finished it under PanVK; with the native Vulkan bridge timeline the acquire fence is handed straight to SurfaceControl.
static void show(DMsg&m,int*fds,int nf,bool strict,u64 epoch,DTimeline*timeline,void*hint_sess,u64*hint_target,u32*adpf_seen,bool*adpf_cross_off){
  timespec ts0; clock_gettime(1,&ts0); u64 t0=(u64)ts0.s*1000000000+(u64)ts0.n;
  __atomic_store_n(&last_show_ns,t0,__ATOMIC_RELEASE);
  beat_kick();
  u64 vs=__atomic_exchange_n(&frame_vsync,0,__ATOMIC_ACQ_REL);
  int pending=-1;
  if(timeline){ pending=timeline->enqueue(timeline,m.seq); if(pending<0){ for(int i=0;i<nf;i++)close(fds[i]); tell(D_FAILED,m.seq,epoch); return; } tell(D_PENDING,m.seq,epoch,pending); }
  if(!timeline)for(int i=0;i<nf;i++){ pollfd q={fds[i],1,0}; int r; do r=poll(&q,1,1000); while(r<0&&*__errno()==4); }
  if(pace&&pace*2<=HZ){ static u64 before; timespec x; clock_gettime(1,&x); u64 at=(u64)x.s*1000000000+(u64)x.n,next=before+1000000000/(u32)pace; if(next>at&&next-at<100000000){ usleep((u32)((next-at)/1000)); at=next; } before=at; } // small, in the app's pages: HarmonyOS waits with the next picture until this one was taken
  sl.lock(); if(!visible||!root){ sl.unlock(); for(int i=0;i<nf;i++)close(fds[i]); bool ok=!timeline||timeline->release(timeline,m.seq,true); tell(ok?D_DONE:D_FAILED,m.seq,epoch); return; }
  Tx*t=ASurfaceTransaction_create(); Flight*f=new Flight; f->seq=m.seq; f->epoch=epoch; f->strict=strict; f->timeline=timeline; bool used[D_MAXL+1]={}; if(m.n>D_MAXL)m.n=D_MAXL; if(!frames++){ LOG("first picture: %u layers",m.n); trigger_repin(9000); } { timespec x; clock_gettime(1,&x); __atomic_store_n(&pulse,((u64)x.s*1000000+(u64)x.n/1000)<<20|(frames&0xfffff),__ATOMIC_RELAXED); } now_n=m.n; memcpy(now_l,m.l,m.n*sizeof(DLayer));
  bool newLayer=false;
  for(u32 i=0;i<m.n;i++){ DLayer&d=m.l[i]; u64 old=onsc[i]; bool wasShown=shown[i];
    if(!layer(t,i,d,d.fence>=0&&d.fence<nf?&fds[d.fence]:nullptr))continue;
    if(!wasShown)newLayer=true;
    f->l[f->n++]={sc[i],old}; used[i]=true; }
  for(int i=0;i<D_MAXL;i++)if(!used[i]&&shown[i]){ ASurfaceTransaction_setVisibility(t,sc[i],0); ASurfaceTransaction_setBuffer(t,sc[i],nullptr,-1); f->l[f->n].s=sc[i]; f->l[f->n++].old=onsc[i]; onsc[i]=0; shown[i]=false; }
  bool bp=timeline&&backpressure_supported();
  bool setBp=(displayQueue.configure(bp,newLayer)||newLayer)&&bp;
  if(setBp)for(int i=0;i<D_MAXL;i++)if(used[i]&&sc[i])set_backpressure(t,sc[i],true);
  for(int i=0;i<f->n;i++)ASurfaceControl_acquire(f->l[i].s); // a turn can replace the surface before complete()
  u64 wait_ns=0; u64 desired=next_slot(timeline!=nullptr,&wait_ns);
  if(wait_ns>0&&wait_ns<50000000ull){ sl.unlock(); usleep((u32)(wait_ns/1000)); sl.lock(); }
  u64 req=displayQueue.requested(desired);
  if(req)ASurfaceTransaction_setDesiredPresentTime(t,(long)req);
  ASurfaceTransaction_setOnComplete(t,f,complete); ASurfaceTransaction_apply(t); ASurfaceTransaction_delete(t); sl.unlock();
  if(hint_sess){
    if(hint_set_threads&&adpf_seen&&adpf_cross_off&&!*adpf_cross_off){
      u32 g=__atomic_load_n(&adpf_gen,__ATOMIC_ACQUIRE);
      if(g!=*adpf_seen){
        *adpf_seen=g;
        int tids[10]; u32 nt=0;
        int st=(int)syscall(178), bt=__atomic_load_n(&beat_tid,__ATOMIC_ACQUIRE);
        tids[nt++]=st; if(bt>0&&bt!=st)tids[nt++]=bt;
        adpf_lk.lock();
        for(u32 i=0;i<adpf_extra_n&&nt<10;i++){ int x=adpf_extra[i]; bool dup=false; for(u32 j=0;j<nt;j++)if(tids[j]==x){ dup=true; break; } if(!dup&&x>0)tids[nt++]=x; }
        adpf_lk.unlock();
        if(nt>2){
          int rc=hint_set_threads(hint_sess,tids,nt);
          LOG("ADPF setThreads(%u tids) -> %d",nt,rc);
          if(rc!=0)*adpf_cross_off=true;
        }
      }
    }
    timespec ts1; clock_gettime(1,&ts1); u64 t1=(u64)ts1.s*1000000000+(u64)ts1.n;
    u64 want=1000000000ull/(u32)(pace?pace:HZ);
    if(hint_target&&*hint_target!=want&&hint_update){ *hint_target=want; hint_update(hint_sess,(long)want); }
    u64 work=t1>t0?t1-t0:1000000ull;
    if(vs&&t1>vs&&t1-vs<80000000ull&&t1-vs>work)work=t1-vs;
    hint_report(hint_sess,(long)work);
  }
  for(int i=0;i<nf;i++)if(fds[i]>=0)close(fds[i]); }
// A new surface shows at once what the last one showed: HarmonyOS itself draws again only when something changes.
static void again(){ Tx*t=ASurfaceTransaction_create(); ASurfaceTransaction_setCrop(t,root,viewport.place({0,0,W,H}));
  for(u32 i=0;i<now_n;i++)layer(t,i,now_l[i],nullptr);
  ASurfaceTransaction_apply(t); ASurfaceTransaction_delete(t); }
// Same surface, new size/rotation: move existing layers without re-binding buffers or leaking pins.
static void refit(){ Tx*t=ASurfaceTransaction_create(); ASurfaceTransaction_setCrop(t,root,viewport.place({0,0,W,H}));
  for(u32 i=0;i<now_n;i++){
    if(!shown[i]||!sc[i])continue;
    const DLayer&d=now_l[i]; ARect dst=viewport.place({d.dst[0],d.dst[1],d.dst[0]+d.dst[2],d.dst[1]+d.dst[3]});
    if(dst.l>=dst.r||dst.t>=dst.b){ ASurfaceTransaction_setVisibility(t,sc[i],0); shown[i]=false; continue; }
    if(d.flags&1){ ARect bounds={0,0,dst.r-dst.l,dst.b-dst.t}; ASurfaceTransaction_setGeometry(t,sc[i],bounds,dst,0); ASurfaceTransaction_setCrop(t,sc[i],bounds); }
    else { ARect src={d.crop[0],d.crop[1],d.crop[0]+d.crop[2],d.crop[1]+d.crop[3]}; ASurfaceTransaction_setGeometry(t,sc[i],src,dst,viewport.turned(d.flags>>2&3)); }
  }
  ASurfaceTransaction_apply(t); ASurfaceTransaction_delete(t); }
static bool unseen; // while HarmonyOS starts it is told to draw, slowly, though no surface is there: without the beat its start stands still at the first picture
static void beat(u64 t,void*c){
  u64 d=t-beat_at; if(d>4000000&&d<45000000)__atomic_store_n(&beat_len,d,__ATOMIC_RELAXED);
  __atomic_store_n(&beat_at,t,__ATOMIC_RELAXED);
  bool want=unseen||__atomic_load_n(&vsync_wanted,__ATOMIC_ACQUIRE)!=0;
  u64 ls=__atomic_load_n(&last_show_ns,__ATOMIC_RELAXED);
  bool warm=visible&&ls&&t>ls&&(t-ls)<500000000ull;
  if(!unseen&&(!visible||(!want&&!warm))){
    __atomic_store_n(&beat_paused,1,__ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    u64 ls2=__atomic_load_n(&last_show_ns,__ATOMIC_ACQUIRE);
    bool warm2=visible&&ls2&&t>ls2&&(t-ls2)<500000000ull;
    if(!unseen&&(!visible||(!__atomic_load_n(&vsync_wanted,__ATOMIC_ACQUIRE)&&!warm2)))return;
    __atomic_store_n(&beat_paused,0,__ATOMIC_RELEASE);
  }
  AChoreographer_postFrameCallback64(c,beat,c);
  static u32 turn; u32 per=(u32)((1000000000+beat_len/2)/beat_len),slow=visible?(u32)pace:30,every=slow&&per>slow?per/slow:1;
  if(((visible&&want)||unseen)&&++turn%every==0){ if(visible&&!__atomic_load_n(&frame_vsync,__ATOMIC_RELAXED))__atomic_store_n(&frame_vsync,t,__ATOMIC_RELEASE); tell(D_VSYNC,t); }
}
static int on_beat_wake(int fd,int,void*c){
  u64 o; while(read(fd,&o,8)==8){}
  if(__atomic_exchange_n(&beat_paused,0,__ATOMIC_ACQ_REL))AChoreographer_postFrameCallback64(c,beat,c);
  return 1;
}
// Hardly any work, but the picture waits for it: like Android's own display threads (nice -8) + dedicated G3 A715 I/O cluster
static void quick(){ syscall(140,0,0,-8); if(is_g3()){ u64 io=0x030ull; syscall(122,0,8,&io); } }
static void*beats(void*){ quick(); __atomic_store_n(&beat_tid,(int)syscall(178),__ATOMIC_RELEASE); void*looper=ALooper_prepare(0); void*c=AChoreographer_getInstance(); beat_wake_fd=eventfd(0,02004000); if(beat_wake_fd>=0)ALooper_addFd(looper,beat_wake_fd,1,1,on_beat_wake,c); AChoreographer_postFrameCallback64(c,beat,c); for(;;)ALooper_pollOnce(-1,nullptr,nullptr,nullptr); return nullptr; }
// ---- those who ask ----
// Of the files of a buffer the one that is the picture's memory. Qualcomm's allocator has it first, MediaTek's behind two of its own (gralloc_extra and what it knows of the buffer)
static int pixels(const NH*h){ for(int i=0;h&&i<h->numFds;i++){ char p[40],l[24]; snprintf(p,sizeof p,"/proc/self/fd/%d",h->data[i]); ssize_t n=readlink(p,l,sizeof l); if((n>=7&&!memcmp(l,"/dmabuf",7))||(n>=17&&!memcmp(l,"anon_inode:dmabuf",17)))return h->data[i]; } return h&&h->numFds>0?h->data[0]:-1; }
// CPU cached on non-Adreno (Mali, Pixel PowerVR) for safe CPU access and atomic-free metadata.
static bool cached(){ static int k=-1; if(k<0)k=access("/dev/kgsl-3d0",0)!=0; return k; }
static void alloc(int s,DMsg&m){ u32 bpp=d_bpp(m.fmt); AHBDesc d; memset(&d,0,sizeof d); d.w=(u32)m.w; d.h=(u32)m.h; d.layers=1; d.format=d_android(m.fmt); d.usage=(cached()?0x33:0x22)|0x100|0x200|0x800; AHB*b=nullptr; int fd=-1,e=AHardwareBuffer_allocate(&d,&b); if(!e){ AHardwareBuffer_describe(b,&d); const NH*h=AHardwareBuffer_getNativeHandle(b); const int mem=pixels(h); u64 st[32]; if(d.stride>=(u32)m.w&&mem>=0&&!fstat(mem,st)){ fd=mem; Buf*q=new Buf; q->ino=st[1]; q->b=b; q->w=(u32)m.w; q->h=(u32)m.h; bl.lock(); q->next=bufs[q->ino&255]; bufs[q->ino&255]=q; nbuf++; bl.unlock(); m.seq=q->ino; m.stride=d.stride*bpp; m.size=(u64)m.stride*d.h; } else { LOG("%dx%d format %u: stride %u px (%u B), fd %d",m.w,m.h,m.fmt,d.stride,d.stride*bpp,mem); AHardwareBuffer_release(b); } } else LOG("%dx%d format %u: %d",m.w,m.h,m.fmt,e); put(s,m,D_HEAD,fd); }
// ---- sound: AAudio takes the samples straight out of the memory shared with HarmonyOS' driver (protocol/pcm.h) ----
struct Snd{ DRing*r; size_t len; AA*a; u32 fb,rate,part,least,most,skips,calls,dry,xruns; long calm; bool on,cut; };
// How much lies ready between HarmonyOS and Android: three parts of 20 ms. Each time it was not enough one more, and after a quiet minute one less, but never again as little as was too little.
static void depth(Snd*q,bool dry){ DRing*r=q->r; const u32 f=r->fill; if(dry){ q->dry++; if(q->cut){ q->least=f+q->part<q->most?f+q->part:q->most; q->cut=false; } if(f+q->part<=q->most)__atomic_store_n(&r->fill,f+q->part,__ATOMIC_RELEASE); q->calm=0; } else if(q->calm>(long)q->rate*60){ q->calm=0; if(f>=q->least+q->part){ __atomic_store_n(&r->fill,f-q->part,__ATOMIC_RELEASE); q->cut=true; } } }
static int feed(AA*a,void*p,void*out,int n){ Snd*q=(Snd*)p; DRing*r=q->r; u8*o=(u8*)out,*d=(u8*)r+4096; u32 sk=__atomic_load_n(&r->skips,__ATOMIC_ACQUIRE),rd=r->rd; if(sk!=q->skips){ q->skips=sk; if((int)(r->skip-rd)>0)rd=r->skip; q->on=false; }
  u32 have=__atomic_load_n(&r->wr,__ATOMIC_ACQUIRE)-rd,want=(u32)n; const bool last=__atomic_load_n(&r->last,__ATOMIC_ACQUIRE); if(!q->on&&(have+q->part>=r->fill||(have&&last)))q->on=true; if(q->on){ q->calm+=n; while(want&&have){ u32 at=rd%r->cap,k=want<have?want:have; if(k>r->cap-at)k=r->cap-at; memcpy(o,d+(size_t)at*q->fb,(size_t)k*q->fb); o+=(size_t)k*q->fb; rd+=k; want-=k; have-=k; } }
  if(want){ memset(o,0,(size_t)want*q->fb); if(q->on&&!last)depth(q,true); q->on=false; } else depth(q,false); __atomic_store_n(&r->rd,rd,__ATOMIC_RELEASE); __atomic_add_fetch(&r->tick,1,__ATOMIC_RELEASE); if(have+q->part<=r->fill||last)syscall(98,&r->tick,1,1,nullptr,nullptr,0);
  if(!(q->calls++&15)){ long f,t; if(!AAudioStream_getTimestamp(a,1,&f,&t)){ timespec x; clock_gettime(1,&x); long h=AAudioStream_getFramesWritten(a)+n-(f+(x.s*1000000000+x.n-t)*(long)q->rate/1000000000); r->hw=h>0&&h<(long)q->rate?(u32)h:0; } else r->hw=(u32)AAudioStream_getBufferSizeInFrames(a);
    const u32 xr=(u32)AAudioStream_getXRunCount(a); if(xr>q->xruns){ q->xruns=xr; AAudioStream_setBufferSizeInFrames(a,AAudioStream_getBufferSizeInFrames(a)+AAudioStream_getFramesPerBurst(a)); } } return 0; }
static void lost(AA*,void*p,int e){ Snd*q=(Snd*)p; LOG("sound ends: %s",AAudio_convertResultToText(e)); __atomic_store_n(&q->r->dead,1,__ATOMIC_RELEASE); __atomic_add_fetch(&q->r->tick,1,__ATOMIC_RELEASE); syscall(98,&q->r->tick,1,1,nullptr,nullptr,0); } // the driver connects again, then to where the sound goes now
static void sound_end(Snd*q){ if(!q)return; if(q->a){ AAudioStream_close(q->a); if(q->part)LOG("sound ends: ran dry %u times, Android %u times, %u ms kept ready, %u ms inside Android",q->dry,q->xruns,q->r->fill*1000/q->rate,q->r->hw*1000/q->rate); } if(q->r)munmap(q->r,q->len); delete q; }
// the microphone: what HarmonyOS does not fetch in time is lost, the newest first
static int hear(AA*,void*p,void*in,int n){ Snd*q=(Snd*)p; DRing*r=q->r; const u8*i=(const u8*)in; u8*d=(u8*)r+4096; u32 w=r->wr,room=r->cap-(w-__atomic_load_n(&r->rd,__ATOMIC_ACQUIRE)),k=(u32)n<room?(u32)n:room; while(k){ u32 at=w%r->cap,c=k<r->cap-at?k:r->cap-at; memcpy(d+(size_t)at*q->fb,i,(size_t)c*q->fb); i+=(size_t)c*q->fb; w+=c; k-=c; } __atomic_store_n(&r->wr,w,__ATOMIC_RELEASE); __atomic_add_fetch(&r->tick,1,__ATOMIC_RELEASE); syscall(98,&r->tick,1,1,nullptr,nullptr,0); return 0; }
static Snd*sound(int s,DMsg&m){ const bool mic=m.type==D_MIC; Snd*q=new Snd; int fd=-1,e=-1; u32 bytes=m.fmt==1?2:m.fmt==3?3:4; if(m.w>=8000&&m.w<=384000&&m.h>0&&m.h<=8&&m.fmt>=1&&m.fmt<=4&&m.stride==bytes*(u32)m.h){ u32 cap=1024; while(cap<(u32)m.w/(mic?12:4))cap*=2; q->fb=m.stride; q->rate=(u32)m.w; if(!mic){ q->part=m.n&&m.n<=cap/8?m.n:cap/8; q->least=q->part*3; q->most=cap; } q->len=4096+(size_t)cap*q->fb;
    fd=memfd_create("msh sound",1); void*p=fd>=0&&!ftruncate(fd,(long)q->len)?mmap(nullptr,q->len,3,1,fd,0):(void*)-1; if(p!=(void*)-1){ q->r=(DRing*)p; q->r->cap=cap; q->r->fill=q->least; AAB*b; if(!(e=AAudio_createStreamBuilder(&b))){ AAudioStreamBuilder_setFormat(b,(int)m.fmt); AAudioStreamBuilder_setSampleRate(b,m.w); AAudioStreamBuilder_setChannelCount(b,m.h); if(mic){ AAudioStreamBuilder_setDirection(b,1); AAudioStreamBuilder_setInputPreset(b,5); } else AAudioStreamBuilder_setPerformanceMode(b,12); /* low latency: without it a phone may choose the way made for saving power, 150 ms long, that takes 80 ms at a sip */ AAudioStreamBuilder_setDataCallback(b,mic?hear:feed,q); AAudioStreamBuilder_setErrorCallback(b,lost,q); e=AAudioStreamBuilder_openStream(b,&q->a); if(e)q->a=nullptr; AAudioStreamBuilder_delete(b); if(!e&&!mic){ const int sip=AAudioStream_getFramesPerBurst(q->a); if(sip>0&&(u32)sip>q->part){ q->least=(u32)sip*2+q->part; if(q->least>cap)q->least=cap; q->r->fill=q->least; } /* more than what is there at once would never come whole */ if(sip>0&&AAudioStream_getPerformanceMode(q->a)==12)AAudioStream_setBufferSizeInFrames(q->a,sip*3>m.w/100?sip*3:m.w/100); LOG("sound: Android takes %d frames at a time, %d ready inside it, way %d",sip,AAudioStream_getBufferSizeInFrames(q->a),AAudioStream_getPerformanceMode(q->a)); } if(!e)e=AAudioStream_requestStart(q->a); } } }
  LOG("%s: %d Hz, %d channels, format %u: %s",mic?"microphone":"sound",m.w,m.h,m.fmt,e?AAudio_convertResultToText(e):"open"); if(e){ sound_end(q); q=nullptr; } m.size=q?q->len:0; put(s,m,D_HEAD,q?fd:-1); if(fd>=0)close(fd); return q; }
#include "video.h"
static int off;
// memory for a picture that is never shown (D_PLAIN). The file keeps it, the buffer's own object is not needed.
static void plain(int s,DMsg&m){ AHBDesc d; memset(&d,0,sizeof d); d.w=(u32)m.size; d.h=d.layers=1; d.format=0x21; d.usage=3|0x30|1u<<24; AHB*b=nullptr; int fd=-1,e=m.size&&m.size<1u<<31?AHardwareBuffer_allocate(&d,&b):-22; if(!e){ const NH*h=AHardwareBuffer_getNativeHandle(b); if(h&&h->numFds>0)fd=h->data[0]; } if(fd<0)LOG("%llu bytes: %d",(unsigned long long)m.size,e); put(s,m,D_HEAD,fd); if(b)AHardwareBuffer_release(b); }
// ---- vibrator: HarmonyOS' vibrator VDI sends VibMsg packets (protocol/vib.h); a daemon thread in Main.java reads them via vibNext() ----
static Lk vl; static VibMsg vib_last; static u32 vib_seq,vib_seen,vib_conns;
static void vib_push(const VibMsg&q){ vl.lock(); vib_last=q; if(vib_last.count>VIB_MAX_STEPS)vib_last.count=VIB_MAX_STEPS; __atomic_add_fetch(&vib_seq,1,__ATOMIC_RELEASE); vl.unlock(); syscall(98,&vib_seq,129,1,nullptr,nullptr,0); }
static void vib_serve(int s){ __atomic_add_fetch(&vib_conns,1,__ATOMIC_ACQ_REL); VibMsg q; for(;;){ iovec v={&q,sizeof q}; msghdr h; memset(&h,0,sizeof h); h.iov=&v; h.iovlen=1; ssize_t r; do r=recvmsg(s,&h,0x40000000); while(r<0&&*__errno()==4); if(r<(ssize_t)sizeof q)break; vib_push(q); } if(__atomic_sub_fetch(&vib_conns,1,__ATOMIC_ACQ_REL)==0){ VibMsg stop; memset(&stop,0,sizeof stop); stop.op=VIB_STOP; vib_push(stop); } }
// how bright HarmonyOS wants the panel; -1 when it has ended
static const int LF=eventfd(0,02000000); static int lit_n=-1; static void lit(int n){ __atomic_store_n(&lit_n,n,__ATOMIC_RELEASE); u64 o=1; write(LF,&o,8); }
static void*vkspawn_lib(){ static void*l=nullptr; static bool tried=false; if(!tried){ tried=true; l=dlopen("libandroidvkspawn.so",2); if(!l)LOG("Android Vulkan bridge: %s",dlerror()); } return l; }
static void*serve(void*p){ int s=(int)(long)p; DMsg*m=new DMsg; Snd*snd=nullptr; int fds[D_MAXL+1]; bool strict=false; u64 epoch=0; DTimeline*timeline=nullptr; void*hint_sess=nullptr; u64 hint_target=0; u32 adpf_seen=0; bool adpf_cross_off=false; for(;;){ int n=get(s,*m,fds,D_MAXL+1); if(n<0)break; if(m->type==D_ALLOC)alloc(s,*m); else if(m->type==D_PLAIN)plain(s,*m); else if(m->type==D_POWER){ if(m->n&&!off)let_go(__atomic_exchange_n(&slept,hold(),__ATOMIC_ACQ_REL)); off=m->n!=0; LOG("HarmonyOS' screen: %s",off?"off":"on"); } else if(m->type==D_LIGHT)lit((int)m->n); else if(m->type==D_AUDIO||m->type==D_MIC){ sound_end(snd); snd=sound(s,*m); } else if(m->type==D_CAMERA){ static void(*go)(int); if(!go)if(void*l=dlopen("libcam.so",2))go=(void(*)(int))dlsym(l,"cam_serve"); for(int i=0;i<n;i++)close(fds[i]); if(go)go(s); break; } else if(m->type==D_VIBRATOR){ for(int i=0;i<n;i++)close(fds[i]); vib_serve(s); break; } else if(m->type==D_VULKAN){ static void(*go)(int,u64); if(!go)if(void*l=vkspawn_lib())go=(void(*)(int,u64))dlsym(l,"android_vk_spawn"); for(int i=0;i<n;i++)close(fds[i]); if(go)go(s,m->seq); break; } else if(m->type==D_VIDEO){ video(s,*m,n?fds[0]:-1); for(int i=0;i<n;i++)close(fds[i]); break; } else if(m->type==D_FREE)buf_drop(m->seq,0,true); else if(m->type==D_VSYNC_CTL){ __atomic_store_n(&vsync_wanted,m->n?1u:0u,__ATOMIC_RELEASE); if(m->n)beat_kick(); } else if(m->type==D_SHOW){ show(*m,fds,n,strict,epoch,timeline,hint_sess,&hint_target,&adpf_seen,&adpf_cross_off); continue; } else if(m->type==D_DISPLAY){ while(!W)usleep(20000); u32 want=m->n; strict=want>=1; if(want==2){ static DTimeline*(*mk)(); if(!mk)if(void*l=vkspawn_lib())mk=(DTimeline*(*)())dlsym(l,"android_vk_timeline"); if(mk)timeline=mk(); } m->type=D_HELLO; m->w=W; m->h=H; m->hz=HZ; m->dpi=DPI; m->n=timeline?2:(strict?1:0); put(s,*m,D_HEAD,-1); quick(); __atomic_store_n(&serve_tid,(int)syscall(178),__ATOMIC_RELEASE); __atomic_store_n(&vsync_wanted,1u,__ATOMIC_RELEASE); beat_kick(); trigger_repin(500); if(!hint_sess&&hint_load()){ void*mgr=hint_mgr(); if(mgr){ int tids[2]={(int)syscall(178),__atomic_load_n(&beat_tid,__ATOMIC_ACQUIRE)}; size_t nt=tids[1]?2:1; hint_target=1000000000ull/(u32)(pace?pace:HZ); hint_sess=hint_create(mgr,tids,nt,(long)hint_target); LOG("ADPF session: %s (target %llu ns, %u threads)",hint_sess?"active":"failed",(unsigned long long)hint_target,(u32)nt); } } cl.lock(); comp=s; epoch=++comp_epoch; cl.unlock(); LOG("display driver connected: %dx%d %d Hz (mode %u)",W,H,HZ,m->n); } for(int i=0;i<n;i++)close(fds[i]); }
  cl.lock(); if(comp==s){ comp=-1; ++comp_epoch; } cl.unlock(); if(hint_sess&&hint_close)hint_close(hint_sess); if(timeline)timeline->detach(timeline); sound_end(snd); close(s); delete m; return nullptr; }
static void*door(void*p){ int l=(int)(long)p; for(;;){ int s=accept4(l,nullptr,nullptr,02000000); if(s<0){ usleep(10000); continue; } u32 who[3]={0,~0u,0},n=12; getsockopt(s,1,17,who,&n); long t; if(who[1]!=getuid()||pthread_create(&t,nullptr,serve,(void*)(long)s))close(s); } return nullptr; }
// the address: the one the runtime makes of MSHDISP (runtime/sys.cc, sun()), with the number of this run of HarmonyOS in it
J int Java_moe_n4tsu_ash_Main_listen(void*,void*,long magic){ static int l=-1; static bool on; int old=l; l=socket(1,5|02000000,0); struct{ unsigned short fam; char p[108]; }a; memset(&a,0,sizeof a); a.fam=1; a.p[1]='m'; for(int i=0;i<8;i++)a.p[2+i]="0123456789abcdef"[(u64)magic>>(60-4*i)&15]; size_t k=strlen(MSHDISP); memcpy(a.p+10,MSHDISP,k); if(bind(l,&a,(u32)(2+10+k))||listen(l,64)){ int e=*__errno(); LOG("listen: %d",e); return e; } (void)old; long t; pthread_create(&t,nullptr,door,(void*)(long)l); if(!on){ on=true; pthread_create(&t,nullptr,beats,nullptr); } return 0; }
J int Java_moe_n4tsu_ash_Main_asleep(void*,void*){ return off; }
// waits until it changes
J int Java_moe_n4tsu_ash_Main_brightness(void*,void*){ u64 o; read(LF,&o,8); return __atomic_load_n(&lit_n,__ATOMIC_ACQUIRE); }
// HarmonyOS has ended: nobody will ask for its buffers again
J void Java_moe_n4tsu_ash_Main_forget(void*,void*){ VibMsg stop; memset(&stop,0,sizeof stop); stop.op=VIB_STOP; vib_push(stop); let_go(__atomic_exchange_n(&slept,(Held*)nullptr,__ATOMIC_ACQ_REL)); sl.lock(); now_n=0; sl.unlock(); bl.lock(); int n=0; for(auto&h:bufs)for(Buf**p=&h;*p;){ Buf*b=*p; b->dead=true; if(b->pins>0){ p=&b->next; continue; } *p=b->next; nbuf--; n++; AHardwareBuffer_release(b->b); delete b; } bl.unlock(); off=0; lit(-1); frames=0; LOG("%d buffers of the last run let go, %u still shown",n,nbuf); }
J int Java_moe_n4tsu_ash_Main_vibNext(void**env,void*,void*out,int cap){ u32 cur=__atomic_load_n(&vib_seq,__ATOMIC_ACQUIRE); while(cur==vib_seen){ syscall(98,&vib_seq,128,cur,nullptr,nullptr,0); cur=__atomic_load_n(&vib_seq,__ATOMIC_ACQUIRE); } VibMsg q; vl.lock(); q=vib_last; vib_seen=__atomic_load_n(&vib_seq,__ATOMIC_ACQUIRE); vl.unlock(); u32 cnt=q.count>VIB_MAX_STEPS?VIB_MAX_STEPS:q.count; int len=5+(int)cnt*2; if(cap<len||!out)return 0; int b[5+VIB_MAX_STEPS*2]; b[0]=(int)q.op; b[1]=(int)q.duration; b[2]=q.amplitude; b[3]=q.effect; b[4]=(int)cnt; for(u32 i=0;i<cnt;i++){ b[5+i]=(int)q.durations[i]; b[5+cnt+i]=(int)q.amplitudes[i]; } ((void(*)(void*,void*,int,int,const int*))((void**)*env)[211])(env,out,0,len,b); return len; }
J long Java_moe_n4tsu_ash_Main_hold(void*,void*,unsigned char asleep){ return (long)(asleep?__atomic_exchange_n(&slept,(Held*)nullptr,__ATOMIC_ACQ_REL):hold()); }
J void Java_moe_n4tsu_ash_Main_shot(void**env,void*,long held,void*to,int w,int h){ Held*q=(Held*)held; size_t n=(size_t)w*(size_t)h*4; u32*o=(u32*)operator new(n); for(size_t i=0;i<n/4;i++)o[i]=0xff000000; paint(q,o,w,h); let_go(q); ((void(*)(void*,void*,int,int,const int*))((void**)*env)[211])(env,to,0,w*h,(const int*)o); operator delete(o); } // 211: SetIntArrayRegion
J void Java_moe_n4tsu_ash_Main_unseen(void*,void*,bool on){ unseen=on; if(on)beat_kick(); }
J long Java_moe_n4tsu_ash_Main_frames(void*,void*){ return (long)frames; }
J long Java_moe_n4tsu_ash_Main_pulse(void*,void*){ return (long)__atomic_load_n(&pulse,__ATOMIC_RELAXED); }
J void Java_moe_n4tsu_ash_Main_surface(void*env,void*,void*surface,int w,int h,int hz,int dpi,int panelW,int panelH,int rotation){
  sl.lock();
  Win*n=(surface&&w>0&&h>0&&panelW>0&&panelH>0)?ANativeWindow_fromSurface(env,surface):nullptr;
  if(n&&n==cur_win&&root){
    ANativeWindow_release(n);
    if(!W){ W=panelW; H=panelH; HZ=hz; DPI=dpi; }
    viewport.fit(W,H,w,h,rotation); pace=hz; visible=true; refit();
    LOG("surface refit %dx%d %d Hz, panel %dx%d rotation %d",w,h,hz,W,H,rotation);
    sl.unlock(); beat_kick(); trigger_repin(350); return;
  }
  visible=false; if(root){ Tx*t=ASurfaceTransaction_create(); ASurfaceTransaction_reparent(t,root,nullptr); ASurfaceTransaction_apply(t); ASurfaceTransaction_delete(t); for(int i=0;i<D_MAXL;i++){ if(sc[i])ASurfaceControl_release(sc[i]); sc[i]=nullptr; if(onsc[i])buf_drop(onsc[i],1,false); onsc[i]=0; shown[i]=false; over[i]=0; } ASurfaceControl_release(root); root=nullptr; }
  if(cur_win){ ANativeWindow_release(cur_win); cur_win=nullptr; }
  if(n){
    root=ASurfaceControl_createFromWindow(n,"msh"); if(root)for(auto&s:sc)s=ASurfaceControl_create(root,"msh layer");
    if(root)cur_win=n; else ANativeWindow_release(n);
    if(!W){ W=panelW; H=panelH; HZ=hz; DPI=dpi; }
    viewport.fit(W,H,w,h,rotation); pace=hz; visible=root!=nullptr; if(root)again();
    LOG("surface %dx%d %d Hz, panel %dx%d rotation %d",w,h,hz,W,H,rotation);
  }
  sl.unlock();
  if(visible){ beat_kick(); trigger_repin(350); }
}
