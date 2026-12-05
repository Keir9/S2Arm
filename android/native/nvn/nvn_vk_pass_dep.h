// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 渲染通道外部依赖只挡片元阶段后，开通道前「要不要补一道到顶点阶段的屏障」的纯逻辑判定，
// 以及窄屏障清位、只读深度原地采样与 64-bit 附件 Bloom 过滤纯逻辑辅助。
// 零 Vulkan 依赖：既给 android/native/nvn/backend_vulkan.c 用，也给宿主单测直接跑。
#ifndef S2A_NVN_VK_PASS_DEP_H
#define S2A_NVN_VK_PASS_DEP_H
#include <stdint.h>

// 此前的、还没对顶点阶段可见的写（按来源分）
enum {
    NVK_PD_W_XFER     = 1u << 0,   // 传输写（缓冲）：拷贝 / 填充 / 更新，可能写进顶点 / 索引 / 间接参数 / 常量缓冲
    NVK_PD_W_XFER_BUF = 1u << 0,
    NVK_PD_W_COMPUTE  = 1u << 1,   // 计算派发的存储缓冲 / 存储图像写（含间接参数）
    NVK_PD_W_GSTORE   = 1u << 2,   // 图形着色器的存储缓冲 / 存储图像写、变换反馈
    NVK_PD_W_ATTACH   = 1u << 3,   // 渲染通道的附件写（只可能被当贴图采样读到）
    NVK_PD_W_XFER_IMG = 1u << 4,   // 传输写（纯图像）：贴图上传 / 拷贝 / blit / 清除 / resolve（只可能被采样读到）
    NVK_PD_W_ALL      = NVK_PD_W_XFER_BUF | NVK_PD_W_COMPUTE | NVK_PD_W_GSTORE | NVK_PD_W_ATTACH | NVK_PD_W_XFER_IMG,
};

// NVN 屏障位（与 nvn_types.h NVN_BARRIER_* 对齐，供窄屏障清位判定与后端共用）
enum {
    NVK_BAR_PRIM  = 0x01u, // NVN_BARRIER_ORDER_PRIMITIVES_BIT
    NVK_BAR_FRAG  = 0x02u, // NVN_BARRIER_ORDER_FRAGMENTS_BIT
    NVK_BAR_TILED = 0x04u, // NVN_BARRIER_ORDER_FRAGMENTS_TILED_BIT
    NVK_BAR_IND   = 0x08u, // NVN_BARRIER_ORDER_INDIRECT_DATA_BIT
    NVK_BAR_TEX   = 0x10u, // NVN_BARRIER_INVALIDATE_TEXTURE_BIT
    NVK_BAR_SH    = 0x20u, // NVN_BARRIER_INVALIDATE_SHADER_BIT
    NVK_BAR_TDESC = 0x40u, // NVN_BARRIER_INVALIDATE_TEXTURE_DESCRIPTOR_BIT
    NVK_BAR_ZCULL = 0x80u, // NVN_BARRIER_INVALIDATE_ZCULL_BIT
};

// 本通道顶点前各阶段的用法
enum {
    NVK_PD_U_VTX_INPUT = 1u << 0,  // 顶点缓冲 / 索引缓冲
    NVK_PD_U_INDIRECT  = 1u << 1,  // 间接绘制参数 / 计数缓冲
    NVK_PD_U_VS_BUF    = 1u << 2,  // 顶点 / 细分 / 几何着色器读常量缓冲 / 存储缓冲 / 纹理缓冲
    NVK_PD_U_VS_TEX    = 1u << 3,  // 顶点 / 细分 / 几何着色器采样贴图 / 读存储图像
    NVK_PD_U_VS_WRITE  = 1u << 4,  // 顶点 / 细分 / 几何着色器写存储或变换反馈
    NVK_PD_U_UNKNOWN   = 1u << 5,  // 用法没看全（保守）
};

// 返回 1 表示开这个通道之前必须先补一道「此前写 → 顶点前各阶段」的屏障。
// 不含片元阶段：通道自己的外部依赖（pass_deps）已经把此前写同步到片元阶段。
static inline int nvk_pd_need_vertex_barrier(uint32_t pending_writes, uint32_t use) {
    if (!pending_writes) return 0;
    // 用法不明，或顶点前阶段本身要写存储（需要和此前的写排先后，免得 WAW）：一律补
    if (use & (NVK_PD_U_UNKNOWN | NVK_PD_U_VS_WRITE)) return 1;
    // 缓冲传输 / 计算 / 图形存储写：可能写进顶点能读到的任何缓冲或贴图
    if (pending_writes & (NVK_PD_W_XFER_BUF | NVK_PD_W_COMPUTE | NVK_PD_W_GSTORE))
        if (use & (NVK_PD_U_VTX_INPUT | NVK_PD_U_INDIRECT | NVK_PD_U_VS_TEX | NVK_PD_U_VS_BUF)) return 1;
    // 附件写与纯图像传输写只会以贴图的形式被读到
    if ((pending_writes & (NVK_PD_W_ATTACH | NVK_PD_W_XFER_IMG)) && (use & NVK_PD_U_VS_TEX)) return 1;
    return 0;
}

// 窄屏障（nvn_gpu_barrier）按 NVN 位能精确清除的 pd 待可见写掩码。
// 0 或含未知高位时走 full_barrier，清全位；仅片元/深度位不清顶点待可见写。
static inline uint32_t nvk_pd_narrow_clear_bits(uint32_t nvn_bits) {
    if (!nvn_bits || (nvn_bits & ~0xffu)) return NVK_PD_W_ALL;
    if (nvn_bits & NVK_BAR_PRIM) return NVK_PD_W_ALL;
    uint32_t clr = 0u;
    if (nvn_bits & (NVK_BAR_TEX | NVK_BAR_TDESC | NVK_BAR_SH | NVK_BAR_IND))
        clr |= NVK_PD_W_ATTACH | NVK_PD_W_XFER_IMG;
    if (nvn_bits & NVK_BAR_IND)
        clr |= NVK_PD_W_XFER_BUF;
    return clr;
}

// 64-bit 2-hash Bloom 位图：O(1) 排除非本通道附件采样，零假阴性。
static inline uint64_t nvk_att_bloom_bits(uint64_t handle) {
    uint64_t h = handle * UINT64_C(0x9e3779b97f4a7c15);
    return (UINT64_C(1) << (h >> 58)) | (UINT64_C(1) << ((h >> 52) & 63u));
}

static inline int nvk_att_bloom_may_hit(uint64_t bloom, uint64_t handle) {
    const uint64_t b = nvk_att_bloom_bits(handle);
    return (bloom & b) == b;
}

// 只读深度反馈判定：
// 返回 1 = 通道已以 DEPTH_STENCIL_READ_ONLY_OPTIMAL + LOAD/NONE + STORE_NONE 开启，原地采样深度零拆通道；
// 返回 2 = 通道已在 feedback_read_mask&(1<<8) 且本笔不写深度，保持只读态避免乒乓重启；
// 返回 0 = 不干预（沿用原逻辑）。
static inline int nvk_ro_ds_feedback_step(int enabled, int has_copy, int pass_ds_ro,
                                          uint16_t cur_read_mask, uint16_t writes,
                                          uint16_t *read_mask, int *sampled_inplace) {
    if (!enabled || has_copy || !read_mask) return 0;
    if (pass_ds_ro && !cur_read_mask && *read_mask == (uint16_t)(1u << 8)) {
        if (sampled_inplace) *sampled_inplace = 1;
        *read_mask = 0u;
        return 1;
    }
    if ((cur_read_mask & (1u << 8)) && !(writes & (1u << 8)) && !(*read_mask & (1u << 8))) {
        *read_mask |= (uint16_t)(1u << 8);
        return 2;
    }
    return 0;
}

// 段内跟踪：哪些写还没对顶点阶段可见
typedef struct { uint32_t pending; } nvk_pd_track;
static inline void nvk_pd_note_write(nvk_pd_track *t, uint32_t w) { t->pending |= w; }
// 一道能到顶点阶段的屏障之后（游戏屏障落成的 full_barrier、或本判定补的那道）：此前的写都可见了
static inline void nvk_pd_note_vertex_barrier(nvk_pd_track *t) { t->pending = 0; }
static inline void nvk_pd_apply_narrow_barrier(nvk_pd_track *t, uint32_t nvn_bits) {
    t->pending &= ~nvk_pd_narrow_clear_bits(nvn_bits);
}
// 开通道：返回要不要先补屏障；补了就清零（调用方在通道外录这道屏障）
static inline int nvk_pd_pass_begin(nvk_pd_track *t, uint32_t use) {
    int need = nvk_pd_need_vertex_barrier(t->pending, use);
    if (need) t->pending = 0;
    return need;
}
// 收通道：本通道写过附件；顶点前或片元阶段有存储写的，再加图形存储写
static inline void nvk_pd_pass_end(nvk_pd_track *t, int storage_writes) {
    t->pending |= NVK_PD_W_ATTACH | (storage_writes ? NVK_PD_W_GSTORE : 0u);
}
#endif
