// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// Zero color masks: production rp_pass/rp_draw/rp_buf and the real Vulkan backend.
// Only resource registration and shader lookup are fixtures; selection is never mocked.
#include "rp_exec.h"
#include "rp_state.h"
#include "rp_res.h"
#include "rp_shader.h"
#include "nvn_unimpl.h"
#include "nvn_dirty.h"
#include "nvn_refl.h"
#include "vk_device.h"
#include "nvn_plat_vk.h"
#include "../../native/direct/spirv_first_color.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdalign.h>
#include <time.h>
#include <pthread.h>
extern uint64_t nvn_vk_dbg_dq_recs(void);
static nvn_gpu_err err;
static unsigned failures, cases;
static int dq_mode, first_color_flag;
static struct rp_prog prog;
#define REQUIRE(x) do { if(!(x)){fprintf(stderr,"assertion failed line %d: %s rc=%d why=%s\n",__LINE__,#x,err.rc.code,err.why);exit(2);} } while(0)
#define GPU(x) REQUIRE(nvn_gpu_ok(x))
const char *const *nvn_plat_vk_instance_exts(uint32_t *n){*n=0;return NULL;}
VkResult nvn_plat_vk_surface_create(VkInstance i,void *w,VkSurfaceKHR *s){(void)i;(void)w;*s=VK_NULL_HANDLE;return VK_ERROR_EXTENSION_NOT_PRESENT;}
int nvn_plat_window_size(void *w,uint32_t *x,uint32_t *y){(void)w;(void)x;(void)y;return 0;}
void nvn_plat_safepoint(void){}
int nvn_plat_flag(const char *n,int d) {
    if (!strcmp(n, "nvk_dq")) return dq_mode;
    if (!strcmp(n, "nvk_first_color_load")) return first_color_flag;
    return d;
}
void nvn_plat_log(int l,const char *c,const char *s){(void)l;fprintf(stderr,"[%s] %s\n",c?c:"",s?s:"");}
static void done(void *u,const nvn_gpu_done *d){(void)u;(void)d;}
void rp_buf_reset(void);
static nvn_gpu_buf buffer(uint64_t bytes,const void *data){nvn_gpu_buf b=NULL;GPU(nvn_gpu_buf_create(bytes,NVN_GPU_MEM_SHARED,data,&b,&err));return b;}
static void *shader_blob(const char *dir, const char *name, size_t *bytes) {
 char path[1024];REQUIRE(snprintf(path,sizeof path,"%s/%s.spv",dir,name)<(int)sizeof path);
 FILE *f=fopen(path,"rb");REQUIRE(f);REQUIRE(!fseek(f,0,SEEK_END));long n=ftell(f);REQUIRE(n>0);rewind(f);
 void *data=malloc((size_t)n);REQUIRE(data);REQUIRE(fread(data,1,(size_t)n,f)==(size_t)n);fclose(f);
 *bytes = (size_t)n;
 return data;
}
static nvn_gpu_shader shader(const char *dir,const char *name,nvn_gpu_stage stage,const nvn_gpu_layout *layout){
 size_t n;
 void *data = shader_blob(dir, name, &n);
 nvn_gpu_shader_src s={0};s.stage=stage;s.kind=NVN_GPU_BLOB_SPIRV;s.entry="main";s.blob=data;s.bytes=n;s.layout=layout;
 if (first_color_flag) {
     if (stage == NVN_GPU_SH_VS) {
         const int proof = s2a_spirv_first_color(data, n, 1);
         prog.first_color_pos = (uint8_t)(proof & FIRST_COLOR_ATTR_MASK);
         prog.first_color_pos_width = (uint8_t)(proof >> FIRST_COLOR_WIDTH_SHIFT);
     }
     if (stage == NVN_GPU_SH_FS) prog.first_color_store = (uint8_t)s2a_spirv_first_color(data, (size_t)n, 0);
 }
 nvn_gpu_shader h=NULL;GPU(nvn_gpu_shader_load(&s,&h,&err));free(data);return h;
}
// A strict fixed registry supplies two color images, optional depth, and one guest pool.
int g_s2a_logfd=2,s2a_nvn_rast_flip;
static alignas(4096) unsigned char guest[4096];
static nvn_gpu_cmd active;
static tex_t textures[3];static nvn_gpu_tex images[3];static nvn_gpu_view views[3];
static nvn_gpu_pass_desc passes[32];static unsigned npass;
// Vulkan 的 DONT_CARE 可能保留旧像素。先记生产决策，再用可见的恶意载入验全覆盖。
static int probe_first_color, force_partial_elide, native_first_color;
static uint64_t fail_arena_bytes;
nvn_gpu_rc __real_nvn_gpu_arena_alloc(nvn_gpu_cmd, uint64_t, uint32_t, nvn_gpu_slice *, nvn_gpu_err *);
nvn_gpu_rc __wrap_nvn_gpu_arena_alloc(nvn_gpu_cmd c, uint64_t bytes, uint32_t align,
                                     nvn_gpu_slice *out, nvn_gpu_err *err) {
    if (fail_arena_bytes && bytes == fail_arena_bytes) {
        fail_arena_bytes = 0;
        *out = (nvn_gpu_slice){0};
        return (nvn_gpu_rc){.code = NVN_GPU_E_OOM};
    }
    return __real_nvn_gpu_arena_alloc(c, bytes, align, out, err);
}
static float actual_viewport_height;
static PFN_vkCmdSetViewport original_viewport;
static PFN_vkCmdBeginRenderPass original_pass_begin;
static VkRect2D actual_areas[8];
static VkAttachmentDescription actual_colors[8];
static unsigned actual_area_count;
static int capture_drs, capture_drs_begin;
static struct { VkRenderPass pass; VkAttachmentDescription color; } captured_passes[32];
static unsigned captured_pass_count;
static pthread_mutex_t captured_pass_mu = PTHREAD_MUTEX_INITIALIZER;
extern __typeof__(vkCreateRenderPass) __real_vkCreateRenderPass;
extern __typeof__(vkGetDeviceProcAddr) __real_vkGetDeviceProcAddr;
VKAPI_ATTR VkResult VKAPI_CALL __wrap_vkCreateRenderPass(VkDevice dev, const VkRenderPassCreateInfo *info,
                                                        const VkAllocationCallbacks *alloc, VkRenderPass *pass) {
    const VkResult result = __real_vkCreateRenderPass(dev, info, alloc, pass);
    if (result == VK_SUCCESS && capture_drs && info->attachmentCount) {
        pthread_mutex_lock(&captured_pass_mu);
        unsigned i = 0;
        while (i < captured_pass_count && captured_passes[i].pass != *pass) i++;
        REQUIRE(i < sizeof captured_passes / sizeof captured_passes[0]);
        if (i == captured_pass_count) captured_pass_count++;
        captured_passes[i].pass = *pass;
        captured_passes[i].color = info->pAttachments[0];
        pthread_mutex_unlock(&captured_pass_mu);
    }
    return result;
}
static VKAPI_ATTR void VKAPI_CALL observe_pass_begin(VkCommandBuffer cmd, const VkRenderPassBeginInfo *info,
                                                    VkSubpassContents contents) {
    if (capture_drs_begin) {
        pthread_mutex_lock(&captured_pass_mu);
        unsigned i = 0;
        while (i < captured_pass_count && captured_passes[i].pass != info->renderPass) i++;
        REQUIRE(i < captured_pass_count);
        REQUIRE(actual_area_count < sizeof actual_areas / sizeof actual_areas[0]);
        actual_colors[actual_area_count] = captured_passes[i].color;
        actual_areas[actual_area_count++] = info->renderArea;
        pthread_mutex_unlock(&captured_pass_mu);
    }
    original_pass_begin(cmd, info, contents);
}
static VKAPI_ATTR void VKAPI_CALL observe_viewport(VkCommandBuffer cmd, uint32_t first, uint32_t count,
                                                  const VkViewport *viewports) {
    if (!first && count) actual_viewport_height = viewports[0].height;
    original_viewport(cmd, first, count, viewports);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL __wrap_vkGetDeviceProcAddr(VkDevice device, const char *name) {
    PFN_vkVoidFunction fn = __real_vkGetDeviceProcAddr(device, name);
    if (fn && !strcmp(name, "vkCmdSetViewport")) {
        original_viewport = (PFN_vkCmdSetViewport)fn;
        return (PFN_vkVoidFunction)observe_viewport;
    }
    if (fn && !strcmp(name, "vkCmdBeginRenderPass")) {
        original_pass_begin = (PFN_vkCmdBeginRenderPass)fn;
        return (PFN_vkVoidFunction)observe_pass_begin;
    }
    return fn;
}
static const uint8_t sentinel_pixel[4] = {255, 0, 255, 255};

void __real_nvn_gpu_pass_begin(nvn_gpu_cmd c,const nvn_gpu_pass_desc *p);
void __wrap_nvn_gpu_pass_begin(nvn_gpu_cmd c, const nvn_gpu_pass_desc *p) {
    REQUIRE(npass < 32);
    passes[npass++] = *p;
    if (probe_first_color && ((!native_first_color && p->color[0].load == NVN_GPU_LOAD_DONTCARE) ||
                              force_partial_elide)) {
        nvn_gpu_pass_desc hostile = *p;
        hostile.color[0].load = NVN_GPU_LOAD_CLEAR;
        for (int k = 0; k < 4; k++) hostile.color[0].clear.f[k] = sentinel_pixel[k] / 255.0f;
        // 真实精确区域保持原样。强制扩大负控故意让恶意载入污染外侧。
        if (!p->area_exact || getenv("S2A_TEST_FORCE_DRS_FULL_AREA")) {
            hostile.area_exact = 0;
            hostile.area_x = hostile.area_y = 0;
            hostile.area_w = hostile.area_h = 0;
        }
        __real_nvn_gpu_pass_begin(c, &hostile);
    } else {
        __real_nvn_gpu_pass_begin(c, p);
    }
}
static uint64_t serial=1;static unsigned emitted;static int completed;
void __real_nvn_gpu_draw(nvn_gpu_cmd c,const nvn_gpu_draw_args *a);
void __wrap_nvn_gpu_draw(nvn_gpu_cmd c,const nvn_gpu_draw_args *a){emitted++;__real_nvn_gpu_draw(c,a);}
uint64_t nvn_ga2ca(uint64_t a){return a;}
int nvn_dpool_base(const void *p,int t){(void)p;(void)t;return 0;}
const prog_t *nvn_prog_snap_get(uint64_t s,uint8_t k[6][8],uint8_t *o,uint8_t t[6]){(void)s;(void)k;(void)o;(void)t;return NULL;}
int rp_shader_resolve(const struct rp_shader_req *q,const struct rp_prog **o){(void)q;*o=&prog;return 0;}
static int fixture_origin=1;
int rp_depth_zero(void){return 0;}int rp_origin_lower_left(void){return fixture_origin;}
uint64_t rp_frame(void) { return 1; }   // #996：rp_draw 首用策略按帧号判（rp_entry.c 的替身）
static uint64_t perf[RP_PERF_N];
void rp_perf_add(int i,uint64_t n){perf[i]+=n;}uint64_t rp_seg_serial(void){return serial;}
uint64_t rp_sub_serial(void){return serial;}uint64_t rp_sub_fence(void){return 1;}
int rp_fence_done(uint64_t f){return !f || completed;}
nvn_gpu_cmd rp_xfer_cmd(uint64_t *last){rp_pass_flush(active);*last=serial;return active;}
void rp_occl_draw(nvn_gpu_cmd c){(void)c;}
int rp_occl_want(void){return 0;}void rp_occl_pass_opened(int d){REQUIRE(!d);}
void rp_occl_pass_closed(void){}void rp_occl_pause(nvn_gpu_cmd c){(void)c;}
static uint64_t write_key,write_id;
int rp_post_gpu_write(uint64_t a,uint64_t n){REQUIRE(!write_id);write_id=rp_buf_gpu_write_note(a,n,&write_key);REQUIRE(write_id);return 1;}
int rp_pool_find(uint64_t a,uint64_t n,const uint8_t **m,uint64_t *s){uint64_t base=(uint64_t)(uintptr_t)guest;if(a<base||n>sizeof guest||a-base>sizeof guest-n)return 0;if(m)*m=guest;if(s)*s=sizeof guest;return 1;}
// Deliberately untracked pool: use the replay core's conservative synchronization.
size_t nvn_dirty_page_size(void){return 4096;}uint64_t nvn_dirty_now(void){return 1;}
uint64_t nvn_dirty_mapping_generation(void){return 1;}int nvn_dirty_tracking_unreliable(void){return 1;}
const void *nvn_dirty_span(const void *a,size_t n){(void)a;(void)n;return NULL;}
long nvn_dirty_page_gens(const void *s,const void *a,size_t l,uint64_t *g,size_t n){(void)s;(void)a;(void)l;(void)g;(void)n;return -1;}
void nvn_dirty_protect(const void *a,size_t n){(void)a;(void)n;}
void rp_view_pin_begin(void){}void rp_view_pin_end(void){}
nvn_gpu_view rp_view_by_id(int i,nvn_gpu_cmd c,tex_t *t){(void)i;(void)c;if (t) memset(t, 0, sizeof *t);return NULL;}
uint32_t rp_storage_srgb_alias(uint32_t f) { (void)f; return 0; }
nvn_gpu_view rp_view_by_id_decl(int i,uint8_t t,uint8_t k,int e,nvn_gpu_cmd c,tex_t *o){(void)i;(void)t;(void)k;(void)e;(void)c;if (o) memset(o, 0, sizeof *o);return NULL;}
nvn_gpu_view rp_view_by_ubo_handle_decl(int i,uint8_t t,uint8_t k,nvn_gpu_cmd c,tex_t *o){return rp_view_by_id_decl(i,t,k,0,c,o);}   // 夹具不另判「没登记」：同 rp_view_by_id_decl 替身
void rp_decl_probe_begin(void){} int rp_decl_probe_end(void){return 0;}
nvn_gpu_pool_table rp_pool_table(nvn_gpu_cmd c,int samp,int base,uint32_t n,uint8_t dtt,uint8_t dcls,const char **why){(void)c;(void)samp;(void)base;(void)n;(void)dtt;(void)dcls;if(why)*why="pool_table_unresolved";return NULL;}   // 本夹具不出整池数组
nvn_gpu_samp rp_samp_by_id(int i){(void)i;return NULL;}
nvn_gpu_samp rp_samp_for_tex(int sid, int tid) { (void)tid; return rp_samp_by_id(sid); }   // #1072：替身不判过滤能力
nvn_gpu_samp rp_samp_for_const_handle(int sid, int tid, int pb, int pn) { (void)pb; (void)pn; return rp_samp_for_tex(sid, tid); }   // 同 rp_samp_for_tex：替身不给默认采样器
// 夹具不提供查询采样器；请求该能力时返回不可用。
nvn_gpu_samp rp_sampler_for_query(void) { return NULL; }
uint32_t rp_fmt_caps(uint32_t f) { return nvn_gpu_format_caps(f); }
int rp_tex_snap_by_id(int i,tex_t *t,view_t *v,int *h){(void)i;(void)t;(void)v;(void)h;return 0;}
uint64_t rp_tex_reg_gen(void){return 1;}uint64_t rp_tex_fact_sig(const uint64_t *h,int n,int b,int c){(void)h;(void)n;(void)b;(void)c;return 0;}
void rp_tex_mark_gpu_written(const tex_t *t){(void)t;}int rp_tex_debug_state(uint64_t s){(void)s;return 0;}
nvn_gpu_tex rp_tex_backend_by_serial(uint64_t s){for(int i=0;i<3;i++)if(textures[i].serial==s)return images[i];return NULL;}
int rp_tex_is_read(const tex_t *t,const rp_pass_read *reads,int n){(void)t;(void)reads;(void)n;REQUIRE(0);return 0;} // 此夹具没有采样或图像绑定。
int rp_tex_storage_aliases(const tex_t *a,const tex_t *b){(void)a;(void)b;return 0;}
nvn_gpu_tex rp_tex_resolve(const tex_t *t,nvn_gpu_cmd c){(void)c;REQUIRE(t);nvn_gpu_tex g=rp_tex_backend_by_serial(t->serial);REQUIRE(g);return g;}
nvn_gpu_view rp_view_for(const tex_t *t,const view_t *v,nvn_gpu_cmd c){(void)c;REQUIRE(t && !v);for(int i=0;i<3;i++)if(textures[i].serial==t->serial)return views[i];REQUIRE(0);return NULL;}
nvn_gpu_view rp_view_for_attach(const tex_t *t,const view_t *v,nvn_gpu_cmd c){return rp_view_for(t,v,c);}
int rp_tex_take_zero(const tex_t *t){(void)t;return 0;}
int nvn_dirty_log_open(const void *s, uint64_t *i, uint64_t *c) { (void)s; (void)i; (void)c; return 0; }   // 本夹具没有脏页追加日志：回放核心走原路径
int nvn_dirty_log_read(const void *s, uint64_t i, uint64_t *c, void (*f)(void *, uintptr_t, uintptr_t), void *u) { (void)s; (void)i; (void)c; (void)f; (void)u; return 0; }
int nvn_dirty_page_armed(const void *s, const void *a) { (void)s; (void)a; return 0; }
int nvn_dirty_block_snapshot(const void *s, const void *a, size_t n, uint64_t *v, uint64_t *e) {
    (void)s; (void)a; (void)n; (void)v; (void)e; return 0;
}

static void clear_color(int slot,int mask,float r,float g,float b) {
    p_clear_color cc={0};cc.index=slot;cc.mask=mask;cc.rgba[0]=r;cc.rgba[1]=g;cc.rgba[2]=b;cc.rgba[3]=1;
    rp_pass_clear_color(active,&cc,&cc);
}
static void draw_mask(uint32_t mask) {
    rp_S.chmask.mask=mask;rp_pso_dirty=1;
    p_draw dr={0};dr.prim=4;dr.count=3;dr.instances=1;rp_draw(active,&dr,NULL,&dr);
}
static unsigned attached(unsigned p) {
    REQUIRE(p<npass);unsigned mask=0;for(unsigned i=0;i<8;i++)if(passes[p].color[i].view)mask|=1u<<i;return mask;
}
static void run_case(struct s2a_vk_device *device,const char *dir,int which) {
    enum {W=64,H=36,BYTES=W*H*4};
    nvn_gpu_open_desc od={0};od.host_device=device;od.app_label="replay-zero-mask";GPU(nvn_gpu_open(&od,&err));
    const int side_effect=which>=5,depth=which==6;
    nvn_gpu_caps caps;nvn_gpu_caps_get(&caps);
    REQUIRE(!(caps.caps & NVN_GPU_CAP_NO_ATTACH_PASS)); // production capability, never overridden by this fixture
    if(side_effect)REQUIRE(caps.atomic_stages & (1u<<NVN_GPU_SH_FS));
    memset(&prog,0,sizeof prog);prog.color_out_mask=0xff;
    nvn_gpu_layout layout={0};
    if(side_effect){
        nvn_gpu_layout_ent *e=&prog.ent[1][0];prog.nent[1]=1;e->cls=NVN_GPU_RES_SSBO;e->src_kind=NVN_RB_SBUFP;
        e->count=1;e->access=NVN_GPU_ACC_RW;e->stages=1u<<NVN_GPU_SH_FS;layout.ent=e;layout.nent=1;
    }
    prog.sh[0]=shader(dir,"depth_state.vert",NVN_GPU_SH_VS,NULL);
    prog.sh[1]=shader(dir,side_effect?"zero_mask_side_effect.frag":"zero_mask_mrt.frag",NVN_GPU_SH_FS,side_effect?&layout:NULL);
    memset(textures,0,sizeof textures);memset(images,0,sizeof images);memset(views,0,sizeof views);
    for(int i=0;i<2+depth;i++){
        nvn_gpu_tex_desc td={0};td.d.target=NVN_TEXTURE_TARGET_2D;td.d.format=i==2?NVN_FORMAT_DEPTH24_STENCIL8:NVN_FORMAT_RGBA8;
        td.d.width=W;td.d.height=H;td.d.depth=td.d.levels=1;td.usage=NVN_GPU_TEX_RENDER|NVN_GPU_TEX_SAMPLED;
        GPU(nvn_gpu_tex_create(&td,&images[i],&err));GPU(nvn_gpu_view_create(images[i],NULL,&views[i],&err));
        textures[i].d=td.d;textures[i].serial=(uint64_t)i+1;
    }
    uint8_t sentinel[BYTES*2+32];memset(sentinel,0xa5,sizeof sentinel);nvn_gpu_buf readback=buffer(sizeof sentinel,sentinel);
    rp_pass_reset();rp_draw_reset();rp_state_reset();nvn_unimpl_reset();memset(guest,0,sizeof guest);write_id=0;
    rp_S.color.logic_op=3;rp_S.poly.mode=NVN_POLYGON_MODE_FILL;rp_S.chmask.mask=0xff;
    completed=0;GPU(nvn_gpu_cmd_begin(NULL,&active,&err));serial++;npass=0;
    p_set_rt target={0};target.n=2;target.color[0]=&textures[0];target.color[1]=&textures[1];if(depth)target.depth=&textures[2];
    rp_pass_set_rt(active,&target);clear_color(0,15,0,0,1);clear_color(1,15,0,0,1);
    if(depth){p_clear_ds ds={0};ds.depth=1;ds.depth_mask=1;ds.stencil_mask=0xff;rp_pass_clear_ds(active,&ds,&ds);}
    rp_pass_flush(active);npass=0;
    nvn_gpu_buf mirror=NULL;uint64_t mirror_off=0;
    if(side_effect){
        rp_S.ssbo[NVN_GPU_SH_FS][0].addr=(uint64_t)(uintptr_t)guest;rp_S.ssbo[NVN_GPU_SH_FS][0].size=16;
        REQUIRE(rp_buf_resolve(active,(uint64_t)(uintptr_t)guest,16,&mirror,&mirror_off));
        // The logical attachments, not this larger viewport, bound rasterization.
        rp_S.has_vp=1;rp_S.vp[0][2]=80;rp_S.vp[0][3]=50;rp_S.vp[0][5]=1;
    }
    unsigned before=emitted,expected_draws=1,expected_passes=1;
    uint8_t expected[2][4]={{255,0,0,255},{0,0,255,255}};
    switch(which){
    case 0: draw_mask(0xf);break;
    case 1:
        draw_mask(0xf);draw_mask(0x7);draw_mask(0xf0);draw_mask(0xf);expected_draws=4;expected_passes=3;
        expected[1][1]=255;expected[1][2]=0;break;
    case 2:
        clear_color(1,15,0,1,0);draw_mask(0xf);expected_passes=2;expected[1][1]=255;expected[1][2]=0;break;
    case 3:
        draw_mask(0xf);clear_color(1,2,0,1,0);draw_mask(0xf);expected_draws=2;expected_passes=3;expected[1][1]=255;break;
    case 4:
        target.color[1]=&textures[0];rp_pass_set_rt(active,&target);draw_mask(0xf0);expected[0][0]=0;expected[0][1]=255;break;
    default:
        draw_mask(0);expected[0][0]=0;expected[0][2]=255;break;
    }
    rp_pass_flush(active);
    REQUIRE(!nvn_unimpl_kinds());REQUIRE(emitted-before==expected_draws);REQUIRE(npass==expected_passes);
    if(which==0||which==2)REQUIRE(attached(0)==1);
    if(which==1){REQUIRE(attached(0)==1);REQUIRE(attached(1)==2);REQUIRE(attached(2)==1);}
    if(which==2)REQUIRE((attached(1)&2) && passes[1].color[1].load==NVN_GPU_LOAD_CLEAR);
    if(which==3){REQUIRE(attached(0)==1);REQUIRE(attached(1)==2);REQUIRE(attached(2)==1);}
    if(which==4)REQUIRE(attached(0)==2);
    if(which==5)REQUIRE(attached(0)==3); // no zero-attachment capability: preserve existing real draw
    if(which==6)REQUIRE(attached(0)==0 && passes[0].depth.view && passes[0].stencil.view);
    for(int i=0;i<2;i++)nvn_gpu_copy_tex_buf(active,images[i],0,0,NULL,readback,(uint64_t)i*BYTES,W*4,BYTES);
    GPU(nvn_gpu_cmd_commit(active,1,done,NULL,&err));GPU(nvn_gpu_fence_wait(1,5000000000ull,&err));completed=1;
    const uint8_t *bytes=nvn_gpu_buf_cpu(readback);unsigned bad=0;
    for(unsigned i=0;i<2;i++)for(unsigned p=0;p<W*H;p++)if(memcmp(bytes+i*BYTES+p*4,expected[i],4))bad++;
    for(unsigned i=BYTES*2;i<sizeof sentinel;i++)if(bytes[i]!=0xa5)bad++;
    uint32_t fragments=0;
    if(side_effect){memcpy(&fragments,(const uint8_t*)nvn_gpu_buf_cpu(mirror)+mirror_off,4);REQUIRE(fragments==W*H);rp_buf_gpu_write_land(write_key,write_id,0);write_id=0;}
    printf("zero-mask dq=%d case=%d draws=%u passes=%u pixels=%u bad=%u fragments=%u\n",dq_mode,which,emitted-before,npass,W*H*2,bad,fragments);
    cases++;failures+=bad;
    rp_pass_reset();rp_draw_reset();rp_buf_reset();nvn_gpu_shader_release(prog.sh[0]);nvn_gpu_shader_release(prog.sh[1]);
    for(int i=0;i<2+depth;i++){nvn_gpu_view_release(views[i]);nvn_gpu_tex_release(images[i]);}
    nvn_gpu_buf_release(readback,NULL,NULL);GPU(nvn_gpu_close(5000000000ull,&err));
}
enum { FULL, QUAD, VIEWPORT, SCISSOR, BLEND, MASK, DISCARD, COLD, POS2, POS3, POS4, EARLY_DS, ALWAYS_CULL, PHYS_POOL, BOUND_UBOS, UBO_ALIAS, UBO_PREP_FAIL };
enum { STRIP_CORNERS, STRIP_FIRST_TRI, STRIP_SECOND_TRI, STRIP_HALF };
enum { VP_DEFAULT, VP_WIDE_INTEGER, VP_WIDE_FRACTIONAL, VP_SHORT_FRACTIONAL, VP_NEGATIVE_HEIGHT, VP_DRS };
enum { DRS_W = 9, DRS_H = 7, DRS_NEXT_X = 12, DRS_NEXT_Y = 11, DRS_NEXT_W = 3, DRS_NEXT_H = 2 };
enum { DRS_END, DRS_DRAW, DRS_DRAW_VIEWPORT, DRS_CLEAR, DRS_CLEAR_FULL };
typedef struct {
    const char *name;
    unsigned cull, front;
    int strip, clockwise, origin_ll, queue_flip, visible;
    int swizzle_y, viewport, strip_shape, drs_next;
} winding_case;

static const winding_case winding_cases[] = {
    {.name = "back-ccw-negative", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW, .visible = 1},
    {.name = "back-cw-negative", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW, .clockwise = 1},
    {.name = "front-ccw-negative", .cull = NVN_FACE_FRONT, .front = NVN_FRONT_FACE_CCW},
    {.name = "front-cw-negative", .cull = NVN_FACE_FRONT, .front = NVN_FRONT_FACE_CCW, .clockwise = 1, .visible = 1},
    {.name = "cull-both", .cull = NVN_FACE_FRONT_AND_BACK, .front = NVN_FRONT_FACE_CCW},
    {.name = "frontface-cw-reject", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CW},
    {.name = "frontface-cw-keep", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CW, .clockwise = 1, .visible = 1},
    {.name = "back-ccw-positive", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW, .origin_ll = 1},
    {.name = "back-cw-positive", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW, .origin_ll = 1, .clockwise = 1, .visible = 1},
    {.name = "queue-flip", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW, .queue_flip = 1},
    {.name = "strip-back-keep", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW, .strip = 1, .visible = 1},
    {.name = "strip-back-reject", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW, .strip = 1, .clockwise = 1},
    {.name = "strip-front-keep", .cull = NVN_FACE_FRONT, .front = NVN_FRONT_FACE_CCW, .strip = 1, .clockwise = 1, .visible = 1},
    {.name = "viewport-encloses", .origin_ll = 1, .visible = 1, .viewport = VP_WIDE_INTEGER},
    {.name = "viewport-fractional-encloses", .visible = 1, .viewport = VP_WIDE_FRACTIONAL},
    {.name = "viewport-fractional-short", .viewport = VP_SHORT_FRACTIONAL},
    {.name = "drs-area", .visible = 1, .viewport = VP_DRS},
    {.name = "drs-next-draw", .visible = 1, .viewport = VP_DRS, .drs_next = DRS_DRAW},
    {.name = "drs-next-viewport", .visible = 1, .viewport = VP_DRS, .drs_next = DRS_DRAW_VIEWPORT},
    {.name = "drs-next-clear", .visible = 1, .viewport = VP_DRS, .drs_next = DRS_CLEAR},
    {.name = "drs-next-full-masked-clear", .visible = 1, .viewport = VP_DRS, .drs_next = DRS_CLEAR_FULL},
    {.name = "viewport-negative-keep", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW,
     .clockwise = 1, .visible = 1, .viewport = VP_NEGATIVE_HEIGHT},
    {.name = "viewport-negative-cull", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW,
     .viewport = VP_NEGATIVE_HEIGHT},
    {.name = "viewport-negative-swizzle-keep", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW,
     .visible = 1, .viewport = VP_NEGATIVE_HEIGHT, .swizzle_y = 1},
    {.name = "swizzle-back-keep", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW,
     .clockwise = 1, .visible = 1, .swizzle_y = 1},
    {.name = "swizzle-back-reject", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW, .swizzle_y = 1},
    {.name = "swizzle-origin-keep", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW,
     .origin_ll = 1, .visible = 1, .swizzle_y = 1},
    {.name = "swizzle-origin-reject", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW,
     .origin_ll = 1, .clockwise = 1, .swizzle_y = 1},
    {.name = "strip-enclosing-first", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW,
     .strip = 1, .visible = 1, .strip_shape = STRIP_FIRST_TRI},
    {.name = "strip-enclosing-second", .cull = NVN_FACE_BACK, .front = NVN_FRONT_FACE_CCW,
     .strip = 1, .visible = 1, .strip_shape = STRIP_SECOND_TRI},
    {.name = "strip-enclosing-culled", .cull = NVN_FACE_FRONT, .front = NVN_FRONT_FACE_CCW,
     .strip = 1, .strip_shape = STRIP_SECOND_TRI},
    {.name = "strip-incomplete", .strip = 1, .strip_shape = STRIP_HALF},
};

static void run_first_color_case(struct s2a_vk_device *device, const char *dir, int which, const winding_case *winding) {
    enum { W = 16, H = 16 };
    const char *names[] = {"triangle", "quad", "viewport", "scissor", "blend", "mask", "discard", "cold-pipe",
                           "cfg-float2", "cfg-float3", "cfg-float4", "cfg-early-depth", "depth-always-cull", "physical-pool",
                           "bound-ubos", "ubo-alias", "ubo-prepare-failure"};
    const int scenario = which;
    const char *name = winding ? winding->name : names[which];
    const int drs = winding && winding->viewport == VP_DRS;
    capture_drs = drs;
    captured_pass_count = 0;
    fixture_origin = winding ? winding->origin_ll : 1;
    s2a_nvn_rast_flip = winding ? winding->queue_flip : 0;
    actual_viewport_height = 0;
    const nvn_gpu_open_desc od = {.host_device = device, .app_label = "replay-first-color-draw"};
    GPU(nvn_gpu_open(&od, &err));
    rp_pass_reset(); rp_draw_reset(); rp_state_reset(); nvn_unimpl_reset();
    memset(&prog, 0, sizeof prog);
    prog.color_out_mask = 0xf;
    prog.attr_mask = 1;
    first_color_flag = 1;
    const int component_position = scenario >= POS2;
    const int bound_ubos = scenario >= BOUND_UBOS;
    const int depth_test = scenario == EARLY_DS || scenario == ALWAYS_CULL;
    const int cull_both = winding && winding->cull == NVN_FACE_FRONT_AND_BACK;
    const int draw_guard = depth_test || cull_both;
    const int target_reject = draw_guard || scenario == PHYS_POOL;
    const unsigned format_width = scenario >= EARLY_DS ? 2 :
                                  component_position ? (unsigned)(scenario - POS2 + 2) : 4;
    const char *v2[] = {"first_color_pos2.vert", "first_color_pos3.vert", "first_color_pos4.vert"};
    const char *vertex = component_position ? v2[format_width - 2] : "tri3.vert";
    const char *fragment = scenario == DISCARD ? "draw_tex_discard.frag" :
                           bound_ubos ? "first_color_bindings.frag" :
                           component_position ? "first_color_cfg.frag" : "solid_green.frag";
    prog.sh[0] = shader(dir, vertex, NVN_GPU_SH_VS, NULL);
    nvn_gpu_layout layout = {0};
    if (bound_ubos) {
        const unsigned sources[] = {NVN_RB_SUPPORT, NVN_RB_DRV0, NVN_RB_CBUF, NVN_RB_C1, NVN_RB_DRV2};
        static const float c1[64] = {1.0f};
        prog.c1_ok = 1u << NVN_GPU_SH_FS;
        prog.c1[NVN_GPU_SH_FS] = (const uint8_t *)c1;
        prog.c1_len[NVN_GPU_SH_FS] = sizeof c1;
        rp_S.samp[NVN_GPU_SH_FS][1] = 3u << 20;
        prog.support_bytes = 2624;
        prog.nent[NVN_GPU_SH_FS] = sizeof sources / sizeof *sources;
        for (unsigned i = 0; i < prog.nent[NVN_GPU_SH_FS]; i++)
            prog.ent[NVN_GPU_SH_FS][i] = (nvn_gpu_layout_ent){
                .binding = i, .cls = NVN_GPU_RES_UBO, .src_kind = sources[i], .count = 1,
                .access = NVN_GPU_ACC_R, .stages = 1u << NVN_GPU_SH_FS,
            };
        layout.ent = prog.ent[NVN_GPU_SH_FS];
        layout.nent = prog.nent[NVN_GPU_SH_FS];
        const float rgba[4] = {0, 1, 0, 1};
        memcpy(guest + 256, rgba, sizeof rgba);
        rp_S.ubo[NVN_GPU_SH_FS][0] = (p_bind_buf){.addr = (uintptr_t)(guest + 256), .size = sizeof rgba};
    }
    prog.sh[1] = shader(dir, fragment, NVN_GPU_SH_FS, bound_ubos ? &layout : NULL);
    const unsigned proof_width = component_position ? (format_width == 2 ? 2 : 3) : 0;
    printf("ordinary-first-color %s: proof=%u/%u/%u expected=1/%u/%d\n", names[which],
           prog.first_color_pos, prog.first_color_pos_width, prog.first_color_store, proof_width, scenario != DISCARD);
    REQUIRE(prog.first_color_pos == 1 && prog.first_color_pos_width == proof_width &&
            prog.first_color_store == (scenario != DISCARD));
    if (getenv("S2A_TEST_WITHDRAW_FIRST_COLOR")) first_color_flag = 0;
    nvn_gpu_tex_desc td = {.d = {.target = NVN_TEXTURE_TARGET_2D, .format = NVN_FORMAT_RGBA8,
                                 .width = W, .height = H, .depth = 1, .levels = 1},
                           .usage = NVN_GPU_TEX_RENDER};
    GPU(nvn_gpu_tex_create(&td, &images[0], &err));
    GPU(nvn_gpu_view_create(images[0], NULL, &views[0], &err));
    static uint8_t color_storage[W * H * 4];
    static pool_t texture_pool = {.mem = color_storage, .size = sizeof color_storage};
    textures[0] = (tex_t){.d = td.d, .serial = 17, .mem = color_storage, .pool = &texture_pool,
                          .L = {.size = sizeof color_storage}};
    if (scenario == PHYS_POOL) textures[0].pool = NULL;
    if (scenario == UBO_ALIAS) {
        static pool_t guest_pool = {.mem = guest, .size = sizeof guest};
        textures[0].pool = &guest_pool;
        textures[0].mem = guest + 256;
        textures[0].off = 256;
    }
    p_set_rt target = {.n = 1, .color = {&textures[0]}};
    if (depth_test) {
        td.d.format = NVN_FORMAT_DEPTH24_STENCIL8;
        GPU(nvn_gpu_tex_create(&td, &images[2], &err));
        GPU(nvn_gpu_view_create(images[2], NULL, &views[2], &err));
        textures[2] = (tex_t){.d = td.d, .serial = 18};
        target.depth = &textures[2];
        rp_S.ds.dt = 1;
        rp_S.ds.df = scenario == EARLY_DS ? NVN_DEPTH_FUNC_NEVER : NVN_DEPTH_FUNC_ALWAYS;
        if (scenario == ALWAYS_CULL) rp_S.poly.cull = NVN_FACE_FRONT_AND_BACK;
    }
    if (winding) {
        rp_S.poly.cull = winding->cull;
        rp_S.poly.front = winding->front;
        if (winding->swizzle_y) rp_S.vp_sw[0][1] = 1;
        if (winding->viewport != VP_DEFAULT) {
            const float viewports[][4] = {
                [VP_WIDE_INTEGER] = {-4, -2, W + 8, H + 4},
                // 左上原点翻 Y 后，起点向上取整、负跨度向零取整也必须覆盖顶行。
                [VP_WIDE_FRACTIONAL] = {-0.25f, -1.25f, W + 2.5f, H + 2.5f},
                [VP_SHORT_FRACTIONAL] = {0, 0, W - 0.75f, H},
                [VP_NEGATIVE_HEIGHT] = {0, H, W, -H},
                [VP_DRS] = {0, 0, DRS_W, DRS_H},
            };
            rp_S.has_vp = 1;
            memcpy(rp_S.vp[0], viewports[winding->viewport], 4 * sizeof(float));
        }
    }
    const float triangle[3][4] = {{-1, -1, 0, 1}, {3, -1, 0, 1}, {-1, 3, 0, 1}};
    const float quads[][4][4] = {
        [STRIP_CORNERS] = {{-1, -1, 0, 1}, {1, -1, 0, 1}, {-1, 1, 0, 1}, {1, 1, 0, 1}},
        [STRIP_FIRST_TRI] = {{-1, -1, 0, 1}, {3, -1, 0, 1}, {-1, 3, 0, 1}, {-1, 3, 0, 1}},
        [STRIP_SECOND_TRI] = {{-1, -1, 0, 1}, {-1, -1, 0, 1}, {-1, 3, 0, 1}, {3, -1, 0, 1}},
        [STRIP_HALF] = {{-1, -1, 0, 1}, {0, -1, 0, 1}, {-1, 1, 0, 1}, {0, 1, 0, 1}},
    };
    const float (*quad)[4] = quads[winding ? winding->strip_shape : STRIP_CORNERS];
    const unsigned count = scenario == QUAD ? 4 : 3;
    const unsigned offset = component_position ? sizeof(float) : 0;
    const unsigned stride = offset + format_width * sizeof(float);
    const size_t bytes = count * stride;
    memset(guest, 0xa5, bytes);
    for (unsigned k = 0; k < count; k++) {
        float attributes[4];
        // 对调两种拓扑第 1、2 号顶点，范围不变，绕向相反。
        const unsigned vertex_index = winding && winding->clockwise && (k == 1 || k == 2) ? 3 - k : k;
        memcpy(attributes, scenario == QUAD ? quad[vertex_index] : triangle[vertex_index], sizeof attributes);
        // 固定 W 的证明不能错误地从 Float4 载入 W。
        if (scenario == POS4) attributes[3] = -2.0f;
        memcpy(guest + k * stride + offset, attributes, format_width * sizeof(float));
    }
    rp_S.nattr = rp_S.nstream = 1;
    rp_S.attr[0].fmt = format_width == 2 ? NVN_FORMAT_RG32F :
                       format_width == 3 ? NVN_FORMAT_RGB32F : NVN_FORMAT_RGBA32F;
    rp_S.attr[0].offset = offset;
    rp_S.stream[0].stride = stride;
    rp_S.vbuf[0] = (NVNbufferRange){.address = (uint64_t)(uintptr_t)guest, .size = bytes};
    rp_S.chmask.mask = scenario == MASK ? 0x5 : 0xf;
    if (scenario == VIEWPORT) {
        rp_S.has_vp = 1;
        rp_S.vp[0][0] = W / 2;
        rp_S.vp[0][2] = W / 2;
        rp_S.vp[0][3] = H;
    }
    if (scenario == SCISSOR) {
        rp_R.has_sc = 1;
        rp_R.sc = (p_scissor){.w = W / 2, .h = H};
    }
    if (scenario == BLEND) {
        rp_S.color.blend_en = 1;
        rp_S.blend[0].src_rgb = rp_S.blend[0].dst_rgb = rp_S.blend[0].src_a = rp_S.blend[0].dst_a = NVN_BLEND_FUNC_ONE;
        rp_S.blend[0].eq_rgb = rp_S.blend[0].eq_a = NVN_BLEND_EQUATION_ADD;
    }
    const p_draw draw = {.prim = scenario == QUAD ? 5 : 4, .count = scenario == QUAD ? 4 : 3,
                         .instances = 1, .base_instance = bound_ubos ? 7 : 0};
    completed = 0; serial++;
    GPU(nvn_gpu_cmd_begin(NULL, &active, &err));
    rp_pass_set_rt(active, &target);
    if (depth_test) {
        const p_clear_ds ds = {.depth = 1.0f, .depth_mask = 1, .stencil_mask = 0xff};
        rp_pass_clear_ds(active, &ds, &ds);
    }
    const float clear[4] = {0, 0, 1, 1};
    nvn_gpu_clear_view(active, views[0], clear, NULL, 0);
    if (scenario != COLD) {
        // 正式管线已有缓存；之后重设已知蓝底，验开遍实际选择与像素。
        rp_draw(active, &draw, NULL, &draw);
        rp_pass_end(active);
        nvn_gpu_clear_view(active, views[0], clear, NULL, 0);
    }
    if (drs) {
        // DQ 在提交时才把 Vulkan 调用落到真实命令缓冲。先封存预热，实测记录跨到围栏完成。
        GPU(nvn_gpu_cmd_commit(active, serial, done, NULL, &err));
        GPU(nvn_gpu_fence_wait(serial, 5000000000ull, &err));
        completed = 1;
        serial++;
        GPU(nvn_gpu_cmd_begin(NULL, &active, &err));
        capture_drs_begin = 1;
        completed = 0;
    }
    if (scenario == UBO_PREP_FAIL) {
        // 绕过暖管线时填的 support 缓存，下一次实际暂存只失败一次。
        prog.support_bytes += 16;
        fail_arena_bytes = prog.support_bytes;
    }
    npass = 0;
    actual_area_count = 0;
    const unsigned before = emitted;
    memset(perf, 0, sizeof perf);
    probe_first_color = 1;
    const char *force_gap = getenv("S2A_TEST_FORCE_COVERAGE_GAP");
    force_partial_elide = (force_gap && !strcmp(name, force_gap)) ||
        (scenario == SCISSOR && getenv("S2A_TEST_FORCE_PARTIAL_ELIDE")) ||
        (winding && !strcmp(name, "back-cw-negative") && getenv("S2A_TEST_FORCE_CULLED_ELIDE"));
    rp_draw(active, &draw, NULL, &draw);
    probe_first_color = force_partial_elide = 0;
    REQUIRE(emitted == before + 1 && npass == 1 && !nvn_unimpl_kinds());
    const int elide = winding ? winding->visible : scenario == FULL || scenario == QUAD ||
                      (component_position && !target_reject && scenario != UBO_ALIAS && scenario != UBO_PREP_FAIL);
    const int expected = elide ? NVN_GPU_LOAD_DONTCARE : NVN_GPU_LOAD_LOAD;
    printf("ordinary-first-color %s: load=%u expected=%d\n", name, passes[0].color[0].load, expected);
    REQUIRE(passes[0].color[0].load == expected && passes[0].color[0].store == NVN_GPU_STORE_STORE);
    REQUIRE(perf[RP_PERF_FIRST_LOAD_SAVED] == (unsigned)(elide && !drs));
    REQUIRE(perf[RP_PERF_FIRST_LOAD_PX] == (unsigned)(elide && !drs ? W * H : 0));
    REQUIRE(perf[RP_PERF_FIRST_LOAD_AREA_SAVED] == (unsigned)drs);
    REQUIRE(perf[RP_PERF_FIRST_LOAD_AREA_PX] == (unsigned)(drs ? DRS_W * DRS_H : 0));
    REQUIRE(perf[RP_PERF_FIRST_LOAD_ALIAS] == (unsigned)(scenario == UBO_ALIAS));
    REQUIRE(!fail_arena_bytes && perf[RP_PERF_FIRST_LOAD_PREPARE] == (unsigned)(scenario == COLD || scenario == UBO_PREP_FAIL));
    const int no_coverage = scenario == VIEWPORT || scenario == SCISSOR ||
                            (winding && !elide && !target_reject);
    REQUIRE(perf[RP_PERF_FIRST_LOAD_COVERAGE] == (unsigned)no_coverage);
    REQUIRE(perf[RP_PERF_FIRST_LOAD_TARGET] == (unsigned)(target_reject || scenario == BLEND || scenario == MASK));
    if (drs && winding->drs_next) {
        const int next = winding->drs_next;
        const int draw_next = next == DRS_DRAW || next == DRS_DRAW_VIEWPORT;
        if (draw_next) {
            const unsigned drawn = emitted;
            if (next == DRS_DRAW_VIEWPORT) {
                static const float inner_viewport[4] = {2, 1, 4, 3};
                rp_R.has_sc = 0;
                rp_S.has_vp = 1;
                memcpy(rp_S.vp[0], inner_viewport, sizeof inner_viewport);
            } else {
                rp_R.has_sc = 1;
                rp_R.sc = (p_scissor){.x = 2, .y = 1, .w = 4, .h = 3};
                rp_S.has_vp = 0;
            }
            rp_draw(active, &draw, NULL, &draw);
            printf("ordinary-first-color %s: inside second draw passes=%u reopens=%llu expected=1/0\n",
                   name, npass, (unsigned long long)perf[RP_PERF_FIRST_LOAD_AREA_REOPEN]);
            REQUIRE(emitted == drawn + 1 && npass == 1 && perf[RP_PERF_FIRST_LOAD_AREA_REOPEN] == 0);
        }
        rp_R.has_sc = next != DRS_CLEAR_FULL;
        rp_R.sc = (p_scissor){.x = DRS_NEXT_X, .y = DRS_NEXT_Y, .w = DRS_NEXT_W, .h = DRS_NEXT_H};
        rp_S.has_vp = 0;
        probe_first_color = 1;
        if (draw_next) rp_draw(active, &draw, NULL, &draw);
        else {
            const p_clear_color red = {.index = 0, .mask = next == DRS_CLEAR_FULL ? 1 : 0xf, .rgba = {1, 0, 0, 1}};
            rp_pass_clear_color(active, &red, &red);
        }
        probe_first_color = 0;
        REQUIRE(npass == 2 && !nvn_unimpl_kinds());
        REQUIRE(passes[1].color[0].load == NVN_GPU_LOAD_LOAD && passes[1].color[0].store == NVN_GPU_STORE_STORE);
        REQUIRE(perf[RP_PERF_FIRST_LOAD_AREA_REOPEN] == 1);
    }
    rp_pass_end(active);
    nvn_gpu_buf readback = buffer(W * H * 4, NULL);
    nvn_gpu_copy_tex_buf(active, images[0], 0, 0, NULL, readback, 0, W * 4, W * H * 4);
    GPU(nvn_gpu_cmd_commit(active, serial, done, NULL, &err));
    GPU(nvn_gpu_fence_wait(serial, 5000000000ull, &err));
    completed = 1;
    capture_drs_begin = 0;
    if (drs) {
        REQUIRE(actual_area_count == (winding->drs_next ? 2u : 1u));
        REQUIRE(!actual_areas[0].offset.x && !actual_areas[0].offset.y);
        const int force_full = getenv("S2A_TEST_FORCE_DRS_FULL_AREA") != NULL;
        printf("ordinary-first-color %s: VkRenderArea=%ux%u VkLoad=%u\n", name,
               actual_areas[0].extent.width, actual_areas[0].extent.height, actual_colors[0].loadOp);
        REQUIRE(actual_areas[0].extent.width == (force_full ? W : DRS_W) &&
                actual_areas[0].extent.height == (force_full ? H : DRS_H));
        REQUIRE(actual_colors[0].loadOp == (native_first_color ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_CLEAR) &&
                actual_colors[0].storeOp == VK_ATTACHMENT_STORE_OP_STORE);
        if (winding->drs_next) {
            printf("ordinary-first-color %s: reopened VkRenderArea=%ux%u VkLoad=%u\n", name,
                   actual_areas[1].extent.width, actual_areas[1].extent.height, actual_colors[1].loadOp);
            REQUIRE(actual_colors[1].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD &&
                    actual_colors[1].storeOp == VK_ATTACHMENT_STORE_OP_STORE);
            REQUIRE(!actual_areas[1].offset.x && !actual_areas[1].offset.y);
            REQUIRE(actual_areas[1].extent.width == W && actual_areas[1].extent.height == H);
        }
    }
    const uint8_t *pixels = nvn_gpu_buf_cpu(readback);
    REQUIRE(pixels != NULL);
    if (winding) {
        printf("ordinary-first-color %s: VkViewport.height=%.9g\n", name, actual_viewport_height);
        const float height = winding->viewport == VP_DEFAULT ? H : rp_S.vp[0][3];
        if (!drs || winding->drs_next == DRS_END)
            REQUIRE(actual_viewport_height == (winding->origin_ll != winding->swizzle_y ? height : -height));
    }
    unsigned bad = 0, sentinels = 0, inside_bad = 0, outside_bad = 0;
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) {
        uint8_t want[4] = {0, 255, 0, 255};
        if ((scenario == VIEWPORT && x < W / 2) || (scenario == SCISSOR && x >= W / 2) ||
            (scenario == DISCARD && x < W / 2) || depth_test ||
            (winding && (winding->viewport == VP_SHORT_FRACTIONAL ? x == W - 1 :
                         winding->strip_shape == STRIP_HALF ? x >= W / 2 : !winding->visible))) {
            want[1] = 0;
            want[2] = 255;
        }
        if (scenario == BLEND) want[2] = 255;
        if (scenario == MASK) want[1] = 0;
        const int inside = x < DRS_W && y < DRS_H;
        if (drs && !inside) {
            const int next_rect = x >= DRS_NEXT_X && x < DRS_NEXT_X + DRS_NEXT_W &&
                                  y >= DRS_NEXT_Y && y < DRS_NEXT_Y + DRS_NEXT_H;
            if (next_rect && winding->drs_next == DRS_CLEAR)
                memcpy(want, (const uint8_t[]){255, 0, 0, 255}, 4);
            else if (!next_rect || (winding->drs_next != DRS_DRAW && winding->drs_next != DRS_DRAW_VIEWPORT))
                memcpy(want, (const uint8_t[]){0, 0, 255, 255}, 4);
        }
        if (drs && winding->drs_next == DRS_CLEAR_FULL) want[0] = 255;
        const uint8_t *actual = pixels + ((y * W + x) * 4);
        sentinels += memcmp(actual, sentinel_pixel, 4) == 0;
        const unsigned mismatch = memcmp(actual, want, 4) != 0;
        bad += mismatch;
        if (inside) inside_bad += mismatch;
        else outside_bad += mismatch;
    }
    printf("ordinary-first-color %s: sentinels=%u pixel-failures=%u\n", name, sentinels, bad);
    if (drs)
        printf("ordinary-first-color %s: inside=%u/%u outside=%u/%u\n", name,
               DRS_W * DRS_H - inside_bad, DRS_W * DRS_H,
               W * H - DRS_W * DRS_H - outside_bad, W * H - DRS_W * DRS_H);
    REQUIRE(!bad);
    rp_buf_reset();
    nvn_gpu_buf_release(readback, NULL, NULL);
    nvn_gpu_shader_release(prog.sh[0]); nvn_gpu_shader_release(prog.sh[1]);
    nvn_gpu_view_release(views[0]); nvn_gpu_tex_release(images[0]);
    if (depth_test) {
        nvn_gpu_view_release(views[2]); nvn_gpu_tex_release(images[2]);
    }
    GPU(nvn_gpu_close(5000000000ull, &err));
    capture_drs = 0;
    first_color_flag = 0;
    fixture_origin = 1;
    s2a_nvn_rast_flip = 0;
}

static void first_color_reject(const char *dir, const char *name, int vertex) {
    size_t bytes;
    void *data = shader_blob(dir, name, &bytes);
    const int proof = s2a_spirv_first_color(data, bytes, vertex);
    free(data);
    printf("ordinary-first-color rejects %s: proof=%d expected=0\n", name, proof);
    REQUIRE(proof == 0);
}

int main(int argc,char **argv) {
    if(argc!=3)return 2;
    dq_mode=atoi(argv[2]);REQUIRE(dq_mode==0||dq_mode==1);
    struct s2a_vk_device device;char why[256];
    if(s2a_vk_device_create(&device,why,sizeof why)){fprintf(stderr,"%s\n",why);return 2;}
    for(int c=0;c<7;c++)run_case(&device,argv[1],c);
    first_color_reject(argv[1], "first_color_dependent.vert", 1);
    first_color_reject(argv[1], "MISSING_ALPHA.frag", 0);
    first_color_reject(argv[1], "WRITE_SAMPLE_MASK.frag", 0);
    first_color_reject(argv[1], "WRITE_DEPTH.frag", 0);
    native_first_color = getenv("S2A_TEST_NATIVE_FIRST_COLOR") != NULL;
    for (int c = FULL; c <= UBO_PREP_FAIL; c++) run_first_color_case(&device, argv[1], c, NULL);
    printf("ordinary-first-color cases=17 pixel-failures=0\n");
    for (unsigned i = 0; i < sizeof winding_cases / sizeof winding_cases[0]; i++) {
        const winding_case *w = &winding_cases[i];
        run_first_color_case(&device, argv[1], w->strip ? QUAD : FULL, w);
    }
    printf("ordinary-first-color winding cases=%zu native=%d pixel-failures=0\n",
           sizeof winding_cases / sizeof winding_cases[0], native_first_color);
    uint64_t records=nvn_vk_dbg_dq_recs();REQUIRE(dq_mode?records>0:records==0);
    REQUIRE(!s2a_vk_device_destroy(&device,1));
    printf("zero-mask cases=%u pixel-failures=%u dq-records=%llu\n",cases,failures,(unsigned long long)records);
    return failures?1:0;
}
