// Screen and texture buffers: replaces the vendor's libdisplay_buffer_vdi_impl. HarmonyOS' programs, Vulkan and Android's window use the same memory and nothing is copied.
// The class layout follows IDisplayBufferVdi of the firmware.
#include "link.h"
#include "ohos.h"
#include "gpu_backend.h"
enum { OK=0, FAIL=-1, BAD=-3, UNSUPPORTED=-5 };
struct AllocInfo { u32 w,h; u64 usage; u32 format,expected; };
struct Plane { u32 offset,hinc,vinc,pad; }; // as libsurface reads them: 16 bytes each, step to the next pixel, step to the next row
struct Layout { u32 format; Vec<Plane> planes; }; static_assert(sizeof(Layout)==32);
// metadata (colour space, HDR...) travels with the buffer in a separate sealed memfd (BufferHandle::reserve[0]),
// never touching pixel dma-buf memory (avoids uncached atomic faults and fits exact-size vendor gralloc buffers).
#include "metadata.h"
using MetaMap = msh_buffer::Mapping;
static u32 bpp(u32 f){ switch(f){ case 0:case 40:return 1; case 3:case 4:case 5:case 6:case 7:case 8:case 9:case 10:case 14:case 15:case 16:case 17:case 18:case 21:case 30:case 31:case 32:case 33:case 41:return 2; case 13:return 3; case 39:return 8; } return 4; }
// Format 38 is plain bytes, as long as "wide": pictures compressed for the GPU (ASTC: animated wallpapers, icons) come as one row of millions of them.
// On non-Mali Android Vulkan GPUs (e.g. Pixel 10 PowerVR) where YUV lacks DRM format modifiers, VK_IMAGE_TILING_LINEAR uses tight row pitch (width * bpp).
static bool tight_yuv(){ static int k=-1; if(k<0)k=msh_gpu::detect()==msh_gpu::Backend::Android&&access("/dev/mali0",F_OK)!=0; return k; }
static bool layout(const AllocInfo&a,u32*stride,u64*size){ if(!a.w||!a.h||(a.format!=38&&(a.w>65536||a.h>65536)))return false; u32 h=(a.h+1)&~1u; bool ty=tight_yuv(); switch(a.format){
  case 24:case 25:case 28:case 29: *stride=ty?((a.w+1)&~1u):((a.w+255)&~255u); *size=(u64)*stride*h*3/2; break; case 35:case 36: *stride=ty?(((a.w+1)&~1u)*2):((a.w*2+255)&~255u); *size=(u64)*stride*h*3/2; break;
  case 22:case 23:case 26:case 27: *stride=ty?((a.w+1)&~1u):((a.w+255)&~255u); *size=(u64)*stride*h*2; break; case 38: *stride=a.w; *size=(u64)a.w*a.h; break;
  default:
    *stride=d_plain(a.usage)?d_tight(a.w*bpp(a.format),bpp(a.format)):d_row(a.w*bpp(a.format),bpp(a.format));
    *size=(u64)*stride*a.h; } if(a.expected>*size)*size=a.expected; return *size<(1ull<<31); }
struct Buffers {
  virtual ~Buffers(){}
  virtual int32_t AllocMem(const AllocInfo&a,BufferHandle*&out)const{ out=nullptr; u32 st; u64 sz; if(!layout(a,&st,&sz)||!sz)return BAD;
    int meta=msh_buffer::allocate_metadata(); if(meta<0)return -6;
    int fd=screen_alloc(a.w,a.h,a.format,a.usage,st,sz); if(fd<0)fd=plain_alloc(sz); if(fd<0){ HiLogPrint(3,6,0xD001400,"mshbuf","%{public}ux%{public}u format %{public}u: %{public}d",a.w,a.h,a.format,errno); close(meta); return -6; }
    auto*h=(BufferHandle*)calloc(1,sizeof(BufferHandle)+2*sizeof(int));
    if(!h){ screen_free(fd,a.format,a.usage); close(fd); close(meta); return -6; }
    h->reserveFds=1; h->reserveInts=1; h->reserve[0]=meta; h->reserve[1]=msh_buffer::tag;
    h->fd=fd; h->width=(int)a.w; h->height=(int)a.h; h->stride=(int)st; h->size=(int)sz; h->format=(int)a.format; h->usage=a.usage; out=h; return OK; }
  virtual void FreeMem(const BufferHandle&c)const{ auto*h=(BufferHandle*)&c; if(h->virAddr)munmap(h->virAddr,h->size); h->virAddr=nullptr; 
    if(h->fd>=0)screen_free(h->fd,(u32)h->format,h->usage);
    if(h->fd>=0)close(h->fd); h->fd=-1; for(u32 i=0;i<h->reserveFds;i++)if(h->reserve[i]>=0)close(h->reserve[i]); free(h); }
  virtual void*Mmap(const BufferHandle&c)const{ auto*h=(BufferHandle*)&c; if(h->virAddr)return h->virAddr; void*p=mmap(0,h->size,PROT_READ|PROT_WRITE,MAP_SHARED,h->fd,0); if(p==MAP_FAILED){ HiLogPrint(3,6,0xD001400,"mshbuf","mmap %{public}d: %{public}d",h->size,errno); return nullptr; } return h->virAddr=p; }
  virtual int32_t Unmap(const BufferHandle&c)const{ auto*h=(BufferHandle*)&c; if(h->virAddr)munmap(h->virAddr,h->size); h->virAddr=nullptr; return OK; }
  virtual int32_t FlushCache(const BufferHandle&h)const{ cpu_sync(h.fd,true); return OK; } virtual int32_t InvalidateCache(const BufferHandle&h)const{ cpu_sync(h.fd,false); return OK; }
  virtual int32_t IsSupportedAlloc(const void*,void*)const{ return UNSUPPORTED; }
  virtual int32_t RegisterBuffer(const BufferHandle&){ return OK; }
  virtual int32_t SetMetadata(const BufferHandle&h,u32 key,const Vec<u8>&v){ MetaMap m(h); if(!m.m)return FAIL; if(v.size()>sizeof m.m->e[0].data)return BAD; int free=-1; for(int i=0;i<15;i++){ auto&e=m.m->e[i]; if(e.key==key+1){ free=i; break; } if(!e.key&&free<0)free=i; } if(free<0)return -6; auto&e=m.m->e[free]; e.key=key+1; e.len=(u32)v.size(); memcpy(e.data,v.b,v.size()); return OK; }
  virtual int32_t GetMetadata(const BufferHandle&h,u32 key,Vec<u8>&v){ MetaMap m(h); if(!m.m)return FAIL; for(auto&e:m.m->e)if(e.key==key+1){ u32 n=e.len<=sizeof e.data?e.len:0; v.resize(n); memcpy(v.b,e.data,n); return OK; } return UNSUPPORTED; }
  virtual int32_t ListMetadataKeys(const BufferHandle&h,Vec<u32>&v){ MetaMap m(h); if(!m.m)return FAIL; u32 n=0; for(auto&e:m.m->e)n+=e.key!=0; v.resize(n); n=0; for(auto&e:m.m->e)if(e.key)v.b[n++]=e.key-1; return OK; }
  virtual int32_t EraseMetadataKey(const BufferHandle&h,u32 key){ MetaMap m(h); if(!m.m)return FAIL; for(auto&e:m.m->e)if(e.key==key+1)e.key=0; return OK; }
  virtual int32_t GetImageLayout(const BufferHandle&h,Layout&l)const{ auto&v=l.planes; u32 st=(u32)h.stride,y=st*(u32)((h.height+1)&~1); int f=h.format; l.format=(u32)f; if(f==24||f==25){ v.resize(3); v.b[0]={0,1,st}; v.b[f==24?1:2]={y,2,st}; v.b[f==24?2:1]={y+1,2,st}; return OK; } if(f==35||f==36){ v.resize(3); v.b[0]={0,2,st}; v.b[f==35?1:2]={y,4,st}; v.b[f==35?2:1]={y+2,4,st}; return OK; } v.resize(1); v.b[0]={0,bpp(f),st}; return OK; }
  virtual int32_t IsSupportAllocPassthrough(const AllocInfo&)const{ return OK; } // every process allocates for itself: no round trip to allocator_host
  virtual int32_t ReAllocMem(const AllocInfo&a,const BufferHandle&,BufferHandle*&out)const{ return AllocMem(a,out); }
  virtual int32_t CloneDmaBufferHandle(const BufferHandle&,BufferHandle*&)const{ return UNSUPPORTED; }
};
EXPORT Buffers*CreateDisplayBufferVdi(){ return new Buffers; }
EXPORT void DestroyDisplayBufferVdi(Buffers*b){ delete b; }
