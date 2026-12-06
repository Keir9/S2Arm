// SPDX-License-Identifier: Apache-2.0
#define main backend_fixture_main
#include "t_backend_vk.c"
#undef main
#include "rp_exec.h"
#include "rp_res.h"
#include "replay_pre_cmd_fixture.h"

void nvn_be_tex_cpu_inferred(const tex_t *t);
int rp_tm_on;
static nvn_gpu_cmd active;
static uint64_t fixture_fence_value;
void rp_perf_add(int i, uint64_t n) { (void)i; (void)n; }
uint64_t rp_sub_serial(void) { return fixture_fence_value + 1; }
uint64_t rp_seg_serial(void) { return fixture_fence_value + 1; }
uint64_t rp_frame(void) { return 0; }   // rp_entry.c 的当前帧号（rp_res.c 贴图 GPU 落回记帧）；本夹具不链 rp_entry.c
int rp_buf_gpu_pending(uint64_t addr, uint64_t n) { (void)addr; (void)n; return 0; }
nvn_gpu_cmd rp_xfer_cmd(uint64_t *sub) { *sub = rp_sub_serial(); return active; }

// 此夹具只有计算和传输命令，始终处在渲染通道外。
void rp_pass_flush(nvn_gpu_cmd c) { CHECK(c == active, "unexpected command stream"); }

static void finish(void) {
    nvn_gpu_err e = {0};
    ++fixture_fence_value;
    CHECK(OK(nvn_gpu_cmd_commit(active, fixture_fence_value, on_done, NULL, &e)), "commit %s", e.why);
    CHECK(OK(nvn_gpu_fence_wait(fixture_fence_value, S2A_TEST_FENCE_NS, &e)), "wait %s", e.why);
    active = NULL;
}

static nvn_gpu_buf sample_pixels(nvn_gpu_pipe pipe, nvn_gpu_samp sampler, int id,
                                 unsigned count, const char *label, nvn_gpu_tex expected_image) {
    const unsigned bytes = count * 4 * sizeof(float);
    nvn_gpu_buf result = make_buf(bytes, NVN_GPU_MEM_SHARED, NULL);
    active = begin_cmd();
    nvn_gpu_view input = rp_view_by_id(id, active, NULL);
    CHECK(input, "registered sample view %s", label);
    if (expected_image) CHECK(nvn_gpu_view_texture(input) == expected_image, "%s shares writer image", label);
    nvn_gpu_binding binds[2] = {{.ent=0,.cls=NVN_GPU_RES_TEX_SAMP},{.ent=1,.cls=NVN_GPU_RES_SSBO}};
    binds[0].u.ts.view = input;
    binds[0].u.ts.samp = sampler;
    binds[1].u.b.buf = result;
    binds[1].u.b.len = bytes;
    nvn_gpu_set_pipe(active, pipe);
    nvn_gpu_bind(active, NVN_GPU_SH_CS, binds, 2);
    nvn_gpu_dispatch(active, pipe, count,1,1,NULL,0);
    finish();
    return result;
}

static void check_pixels(nvn_gpu_pipe pipe, nvn_gpu_samp sampler, int id, const char *label,
                         int rg, int written) {
    nvn_gpu_buf result = sample_pixels(pipe, sampler, id, 2, label, NULL);
    const float *got = (const float *)buf_cpu(result);
    for (int i=0; i<2; ++i) {
        const float want[4] = {written ? i+1 : 0, written ? -2 : 0, written && !rg ? 3 : 0,
                               rg ? 1.0f : written ? 0.5f : 0.0f};
        CHECK(!memcmp(&got[4*i],want,sizeof want), "%s texel %d want %g/%g/%g/%g got %g/%g/%g/%g",
              label,i,want[0],want[1],want[2],want[3],got[4*i],got[4*i+1],got[4*i+2],got[4*i+3]);
    }
    nvn_gpu_buf_release(result,NULL,NULL);
}

static void volume_case(const char *dir, const char *variant, int rg, int flat, int early) {
    nvn_gpu_layout_ent ent[2] = {
        {.set=0,.binding=0,.count=1,.cls=NVN_GPU_RES_IMAGE,.access=NVN_GPU_ACC_W,.stages=1u<<NVN_GPU_SH_CS},
        {.set=0,.binding=1,.count=1,.cls=NVN_GPU_RES_SSBO,.access=NVN_GPU_ACC_W,.stages=1u<<NVN_GPU_SH_CS}
    };
    nvn_gpu_layout layout = {.ent=ent,.nent=1};
    char name[64];
    snprintf(name,sizeof name,"%s-store.comp",variant);
    nvn_gpu_shader st=NULL, sm=NULL;
    nvn_gpu_pipe store=mk_cpipe(dir,name,&layout,&st);
    snprintf(name,sizeof name,"%s-sample.comp",variant);
    ent[0].cls=NVN_GPU_RES_TEX_SAMP; ent[0].access=NVN_GPU_ACC_R; layout.nent=2;
    nvn_gpu_pipe sample=mk_cpipe(dir,name,&layout,&sm);
    CHECK(store && sample,"compiled both %s shaders",variant);
    if (!store || !sample) return;
    nvn_gpu_samp sampler=NULL; samp_par params={0}; nvn_gpu_err e={0};
    CHECK(OK(nvn_gpu_samp_create(&params,&sampler,&e)),"create sampler");
    pool_t pool={0};
    tex_t writer={.serial=1,.pool=&pool};
    writer.d=(nvn_texdesc){.target=flat ? NVN_TEXTURE_TARGET_2D : NVN_TEXTURE_TARGET_3D,
        .format=rg ? NVN_FORMAT_RG16F : NVN_FORMAT_RGBA16F,.width=4,.height=4,
        .depth=flat ? 1u : 4u,.levels=1,.flags=NVN_TEXTURE_FLAGS_IMAGE};
    nvn_tex_layout(&writer.d,&writer.L);
    pool.size=2*writer.L.size;
    pool.mem=calloc(1,pool.size);
    if (!pool.mem) abort();
    writer.mem=pool.mem;
    tex_t reader=writer, other=writer;
    reader.serial=2; other.serial=3;
    other.mem+=writer.L.size; other.off=(int64_t)writer.L.size;
    nvn_be_reg_tex(1,&writer,NULL); nvn_be_reg_tex(2,&reader,NULL); nvn_be_reg_tex(3,&other,NULL);
    if (early == 2) {
        nvn_be_tex_cpu_inferred(&reader);
        check_pixels(sample,sampler,2,"CPU alias materialized first",rg,0);
    }
    active=begin_cmd();
    CHECK(rp_tex_resolve(&writer,active),"writer materialized");
    finish();
    if (early != 2) nvn_be_tex_cpu_inferred(&reader);
    if (early == 1) check_pixels(sample,sampler,2,"reader before GPU write",rg,0);
    active=begin_cmd();
    nvn_gpu_binding out={.ent=0,.cls=NVN_GPU_RES_IMAGE};
    const int ready = rp_tex_ensure_storage(&writer, active);
    CHECK(ready, "storage writer upgraded before descriptor binding");
    if (!ready) { nvn_gpu_cmd_abort(active); return; }
    out.u.view=rp_view_by_id(1,active,NULL);
    nvn_gpu_set_pipe(active,store); nvn_gpu_bind(active,NVN_GPU_SH_CS,&out,1);
    nvn_gpu_dispatch(active,store,2,1,1,NULL,0);
    rp_tex_mark_gpu_written(&writer);
    nvn_gpu_barrier(active,NVN_BARRIER_ORDER_PRIMITIVES_BIT|NVN_BARRIER_INVALIDATE_TEXTURE_BIT);
    finish();
    check_pixels(sample,sampler,1,"writer control",rg,1);
    check_pixels(sample,sampler,2,variant,rg,1);
    check_pixels(sample,sampler,3,"other offset control",rg,0);
    // A later explicit CPU update through the reader must win over the previous GPU store.
    memset(reader.mem,0,reader.L.size);
    tex_t cpu_writer = reader;
    if (early == 2) cpu_writer.serial = 4;  // WriteTexels may precede the first descriptor bind.
    nvn_be_tex_cpu_written(&cpu_writer);
    check_pixels(sample,sampler,2,"newer CPU write",rg,0);
    check_pixels(sample,sampler,1,"newer CPU write through alias",rg,0);
    rp_res_reset();
    free(pool.mem);
    nvn_gpu_samp_release(sampler); nvn_gpu_shader_release(st); nvn_gpu_shader_release(sm);
}
// 读回同一张 R8 渐变图。只有登记对象和视图改变，四个 texel 的内容始终不变。
static void builder_swizzle_case(const char *dir) {
    nvn_gpu_layout_ent ent[] = {
        {.set=0, .binding=0, .count=1, .cls=NVN_GPU_RES_TEX_SAMP, .access=NVN_GPU_ACC_R, .stages=1u<<NVN_GPU_SH_CS},
        {.set=0, .binding=1, .count=1, .cls=NVN_GPU_RES_SSBO, .access=NVN_GPU_ACC_W, .stages=1u<<NVN_GPU_SH_CS}
    };
    nvn_gpu_layout layout = {.ent=ent, .nent=2};
    nvn_gpu_shader shader = NULL;
    nvn_gpu_pipe pipe = mk_cpipe(dir, "RGBA2D-sample.comp", &layout, &shader);
    samp_par params = {0};
    nvn_gpu_samp sampler = NULL;
    nvn_gpu_err err = {0};
    CHECK(pipe && OK(nvn_gpu_samp_create(&params, &sampler, &err)), "create R8 sampling pipeline");
    if (!pipe || !sampler) return;

    pool_t pool = {0};
    tex_t writer = {.serial=11, .pool=&pool, .set_swz=1, .swz=2 | 1 << 9};
    writer.d = (nvn_texdesc){.target=NVN_TEXTURE_TARGET_2D, .format=NVN_FORMAT_R8,
                             .width=4, .height=1, .depth=1, .levels=1};
    nvn_tex_layout(&writer.d, &writer.L);
    pool.size = writer.L.size;
    writer.mem = pool.mem = calloc(1, pool.size);
    if (!pool.mem) abort();
    const uint8_t ramp[] = {0, 64, 128, 255};
    active = begin_cmd();
    nvn_gpu_tex image = rp_tex_resolve(&writer, active);
    CHECK(image, "create shared R8 texture");
    if (!image) { nvn_gpu_cmd_abort(active); return; }
    nvn_gpu_tex_upload(active, image, 0, 0, NULL, ramp, sizeof ramp, sizeof ramp);
    rp_tex_mark_gpu_written(&writer);
    finish();

    const unsigned alpha_from_red = 1 | 1 << 3 | 1 << 6 | 2 << 9;
    const view_t override = {.set_swizzle=1, .swz={0, 0, 0, 2}};
    const struct {
        const char *label;
        unsigned packed;
        int set;
        const view_t *view;
        uint8_t rgb[3]; // 2 取渐变红分量；0 和 1 取常量。
        uint8_t alpha[4];
    } cases[] = {
        {"R001 writer", writer.swz, 1, NULL, {2,0,0}, {255,255,255,255}},
        {"111R alias", alpha_from_red, 1, NULL, {1,1,1}, {0,64,128,255}},
        {"explicit zero", 0, 1, NULL, {0,0,0}, {0,0,0,0}},
        {"view overrides builder", alpha_from_red, 1, &override, {0,0,0}, {0,64,128,255}},
        {"default identity", 0, 0, NULL, {2,0,0}, {255,255,255,255}},
    };
    for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; ++k) {
        tex_t reader = writer;
        reader.serial += k;
        reader.swz = cases[k].packed;
        reader.set_swz = cases[k].set;
        nvn_be_reg_tex(1, &reader, cases[k].view);
        nvn_gpu_buf result = sample_pixels(pipe, sampler, 1, 4, cases[k].label, image);
        const float *pixels = (const float *)buf_cpu(result);
        for (unsigned i = 0; i < 4; ++i) {
            for (unsigned ch = 0; ch < 4; ++ch) {
                const unsigned want = ch == 3 ? cases[k].alpha[i] :
                    cases[k].rgb[ch] == 2 ? ramp[i] : 255u * cases[k].rgb[ch];
                const float got = pixels[4*i + ch] * 255.0f;
                CHECK(fabsf(got - (float)want) < 0.5f, "%s texel %u channel %u expected %u got %.2f",
                      cases[k].label, i, ch, want, got);
            }
        }
        nvn_gpu_buf_release(result, NULL, NULL);
    }
    rp_res_reset();
    free(pool.mem);
    nvn_gpu_samp_release(sampler);
    nvn_gpu_shader_release(shader);
}
int main(int argc,char **argv) {
    if(argc!=2) return 2;
    char why[256]={0};
    if(s2a_vk_device_create(&g_dev,why,sizeof why)) { fprintf(stderr,"%s\n",why); return 2; }
    printf("device: %s\n",g_dev.properties.deviceName);
    g_desc=(nvn_gpu_open_desc){.host_device=&g_dev,.app_label="storage-alias"};
    if(!open_backend()) return 2;
    builder_swizzle_case(argv[1]);
    volume_case(argv[1],"RG3D",1,0,0);
    volume_case(argv[1],"RGBA3D",0,0,1);
    volume_case(argv[1],"RGBA2D",0,1,0);
    volume_case(argv[1],"RG3D",1,0,2);
    nvn_gpu_err e={0};
    CHECK(OK(nvn_gpu_close(5000000000ull,&e)),"close");
    s2a_vk_device_destroy(&g_dev,1);
    printf("replay storage alias failures=%d\n",g_fail);
    return g_fail!=0;
}
