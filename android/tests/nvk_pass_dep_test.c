// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
// 宿主单测：android/native/nvn/nvn_vk_pass_dep.h（通道外部依赖只挡片元后，开通道前哪些情况必须补一道到顶点阶段的屏障，
// 以及 XFER_BUF vs XFER_IMG 拆分、窄屏障清位、ro_ds 原地采样与 64-bit 附件 Bloom 判定）。
// 期望按 Vulkan 同步语义手算：顶点前各阶段要读的东西，此前有写、而且这些写还没经过一道到顶点阶段的屏障，就必须补。
#include <stdio.h>
#include "nvn_vk_pass_dep.h"

static int fails, checks;
#define CHECK(id, cond) do { checks++; if (!(cond)) { printf("FAIL %s: %s\n", id, #cond); fails++; } } while (0)

int main(void) {
    // ① 传输写顶点缓冲（上传 / 拷贝）后紧接着画：顶点输入要读 → 必须补
    { nvk_pd_track t = {0}; nvk_pd_note_write(&t, NVK_PD_W_XFER);
      CHECK("①", nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT | NVK_PD_U_VS_BUF) == 1); }
    // ② 计算写间接参数后画：取间接参数要读 → 必须补
    { nvk_pd_track t = {0}; nvk_pd_note_write(&t, NVK_PD_W_COMPUTE);
      CHECK("②", nvk_pd_pass_begin(&t, NVK_PD_U_INDIRECT | NVK_PD_U_VTX_INPUT) == 1); }
    // ③ 顶点着色器采样上一个通道的附件：上一通道收时记了附件写 → 必须补
    { nvk_pd_track t = {0}; nvk_pd_pass_end(&t, 0);
      CHECK("③", nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT | NVK_PD_U_VS_TEX) == 1); }
    // ④ 不用补：后处理链，上一通道只写了附件，这一通道顶点阶段只读顶点 / 常量缓冲、不采样贴图（采样在片元，外部依赖照旧挡）
    { nvk_pd_track t = {0}; nvk_pd_pass_end(&t, 0);
      CHECK("④", nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT | NVK_PD_U_VS_BUF) == 0); }

    // 其余边界
    // ⑤ 什么写都没有：不补
    { nvk_pd_track t = {0}; CHECK("⑤", nvk_pd_pass_begin(&t, NVK_PD_U_UNKNOWN | NVK_PD_U_VS_WRITE | NVK_PD_U_VS_TEX) == 0); }
    // ⑥ 用法没看全：只要有待可见的写就补（按最坏算）
    { nvk_pd_track t = {0}; nvk_pd_pass_end(&t, 0); CHECK("⑥", nvk_pd_pass_begin(&t, NVK_PD_U_UNKNOWN) == 1); }
    // ⑦ 顶点前着色器有写：和此前的附件写也要排先后 → 补
    { nvk_pd_track t = {0}; nvk_pd_pass_end(&t, 0); CHECK("⑦", nvk_pd_pass_begin(&t, NVK_PD_U_VS_WRITE) == 1); }
    // ⑧ 上一通道片元有存储写（如写存储缓冲），这一通道顶点读缓冲 → 补；只写附件则 ④ 不补
    { nvk_pd_track t = {0}; nvk_pd_pass_end(&t, 1); CHECK("⑧", nvk_pd_pass_begin(&t, NVK_PD_U_VS_BUF) == 1); }
    // ⑨ 补过一次就清零：紧接着再开一个只读顶点缓冲的通道，此间没有新写 → 不再补
    { nvk_pd_track t = {0}; nvk_pd_note_write(&t, NVK_PD_W_XFER);
      int a = nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT); int b = nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT);
      CHECK("⑨", a == 1 && b == 0); }
    // ⑩ 游戏屏障（落成 full_barrier，能到顶点阶段）之后此前的写都可见 → 不补
    { nvk_pd_track t = {0}; nvk_pd_note_write(&t, NVK_PD_W_XFER | NVK_PD_W_COMPUTE); nvk_pd_note_vertex_barrier(&t);
      CHECK("⑩", nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT | NVK_PD_U_INDIRECT) == 0); }
    // ⑪ 附件写被后来的传输写叠上：附件 + 传输都待可见，这一通道只读顶点缓冲 → 因传输写要补
    { nvk_pd_track t = {0}; nvk_pd_pass_end(&t, 0); nvk_pd_note_write(&t, NVK_PD_W_XFER);
      CHECK("⑪", nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT) == 1); }
    // ⑫ 链式后处理：连续 5 个通道都只写附件、顶点阶段都不采样 → 一次都不补（这正是排空省下来的地方）
    { nvk_pd_track t = {0}; int n = 0;
      for (int i = 0; i < 5; i++) { n += nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT | NVK_PD_U_VS_BUF); nvk_pd_pass_end(&t, 0); }
      CHECK("⑫", n == 0); }

    // ⑬ R3-B：XFER_BUF vs XFER_IMG 拆分——纯图像传输不挡顶点缓冲/间接读取，但挡顶点采样贴图；缓冲传输仍挡顶点读取
    { nvk_pd_track t = {0}; nvk_pd_note_write(&t, NVK_PD_W_XFER_IMG);
      CHECK("⑬a-img-no-vtx-bar", nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT | NVK_PD_U_INDIRECT | NVK_PD_U_VS_BUF) == 0);
      CHECK("⑬b-img-vs-tex-bar", nvk_pd_pass_begin(&t, NVK_PD_U_VS_TEX) == 1);
      nvk_pd_note_write(&t, NVK_PD_W_XFER_BUF);
      CHECK("⑬c-buf-vtx-bar", nvk_pd_pass_begin(&t, NVK_PD_U_VTX_INPUT) == 1); }

    // ⑭ R3-B：窄屏障清位——FRAG/ZCULL 不清顶点位；TEX/SH 只清 ATTACH|XFER_IMG 不清 XFER_BUF；IND 清 XFER_BUF|XFER_IMG|ATTACH；PRIM/0 清全位
    { CHECK("⑭a-frag-no-clear", nvk_pd_narrow_clear_bits(NVK_BAR_FRAG | NVK_BAR_TILED | NVK_BAR_ZCULL) == 0u);
      CHECK("⑭b-tex-clear", nvk_pd_narrow_clear_bits(NVK_BAR_TEX) == (NVK_PD_W_ATTACH | NVK_PD_W_XFER_IMG));
      CHECK("⑭c-sh-clear", nvk_pd_narrow_clear_bits(NVK_BAR_SH) == (NVK_PD_W_ATTACH | NVK_PD_W_XFER_IMG));
      CHECK("⑭d-ind-clear", nvk_pd_narrow_clear_bits(NVK_BAR_IND) == (NVK_PD_W_XFER_BUF | NVK_PD_W_XFER_IMG | NVK_PD_W_ATTACH));
      CHECK("⑭e-prim-clear-all", nvk_pd_narrow_clear_bits(NVK_BAR_PRIM) == NVK_PD_W_ALL);
      CHECK("⑭f-zero-fallback-all", nvk_pd_narrow_clear_bits(0u) == NVK_PD_W_ALL);
      nvk_pd_track t = {0};
      nvk_pd_note_write(&t, NVK_PD_W_ATTACH | NVK_PD_W_XFER_IMG | NVK_PD_W_XFER_BUF);
      nvk_pd_apply_narrow_barrier(&t, NVK_BAR_TEX);
      CHECK("⑭g-tex-keeps-xbuf", t.pending == NVK_PD_W_XFER_BUF);
      nvk_pd_apply_narrow_barrier(&t, NVK_BAR_IND);
      CHECK("⑭h-ind-clears-xbuf", t.pending == 0u); }

    // ⑮ R3-I：ro_ds 原地采样与保持只读态判定
    { uint16_t rm = (uint16_t)(1u << 8); int sampled = 0;
      int r1 = nvk_ro_ds_feedback_step(1, 0, 1, 0, 0, &rm, &sampled);
      CHECK("⑮a-inplace-hit", r1 == 1 && rm == 0 && sampled == 1);
      // 处于 feedback_read_mask&(1<<8) 时，不写深度也不采样深度的后续绘制保持只读态，避免乒乓拆通道
      rm = 0; sampled = 0;
      int r2 = nvk_ro_ds_feedback_step(1, 0, 0, (uint16_t)(1u << 8), 0, &rm, &sampled);
      CHECK("⑮b-stay-ro", r2 == 2 && rm == (uint16_t)(1u << 8) && sampled == 0);
      // 若后续绘制写深度，必须退出只读态（不得强留 read_mask）
      rm = 0; sampled = 0;
      int r3 = nvk_ro_ds_feedback_step(1, 0, 0, (uint16_t)(1u << 8), (uint16_t)(1u << 8), &rm, &sampled);
      CHECK("⑮c-write-exits-ro", r3 == 0 && rm == 0 && sampled == 0);
      // 开关关闭（=0）时完全回退
      rm = (uint16_t)(1u << 8); sampled = 0;
      int r4 = nvk_ro_ds_feedback_step(0, 0, 1, 0, 0, &rm, &sampled);
      CHECK("⑮d-disabled-rollback", r4 == 0 && rm == (uint16_t)(1u << 8) && sampled == 0);
      // 存在反馈拷贝或混有颜色只读时原地优化不误触发
      rm = (uint16_t)(1u << 8); sampled = 0;
      int r5 = nvk_ro_ds_feedback_step(1, 1, 1, 0, 0, &rm, &sampled);
      CHECK("⑮e-copy-bypass", r5 == 0 && rm == (uint16_t)(1u << 8) && sampled == 0); }

    // ⑯ R3-I：64-bit 附件 Bloom 过滤（零假阴性、空集必拒、非附件高拒率）
    { uint64_t empty = 0;
      CHECK("⑯a-empty-rejects", !nvk_att_bloom_may_hit(empty, 0x1000ull));
      uint64_t bloom = 0;
      const uint64_t attached[3] = {0x70001000ull, 0x70002080ull, 0x70003140ull};
      for (int i = 0; i < 3; i++) bloom |= nvk_att_bloom_bits(attached[i]);
      int fn = 0;
      for (int i = 0; i < 3; i++) if (!nvk_att_bloom_may_hit(bloom, attached[i])) fn++;
      CHECK("⑯b-zero-false-negative", fn == 0 && bloom != 0);
      int rejected = 0;
      for (uint64_t k = 1; k <= 256; k++)
          if (!nvk_att_bloom_may_hit(bloom, 0x90000000ull + k * 0x40ull)) rejected++;
      CHECK("⑯c-high-reject-rate", rejected > 200); }

    if (fails) { printf("nvk_pass_dep_test：%d / %d 条不通过\n", fails, checks); return 1; }
    printf("PASS: nvk_pass_dep %d 条\n", checks);
    return 0;
}
