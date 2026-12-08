// SPDX-License-Identifier: MIT
// 宿主夹具的提交线程身份桩：rp_draw.c 走 rp_submit_thread.h 的内联判定，
// 真实定义在 rp_exec.c（整份回放主循环，夹具不链）。夹具里没有提交线程，
// g_sub_tp 恒 0 即「不在提交线程上」。
#include <stdatomic.h>
#include <stdint.h>

_Atomic uintptr_t g_sub_tp;

// 夹具不链 rp_pass.c（测试自带 rp_pass_peek_draw 等替身，避免和真实现重复定义）。
// 其余 rp_draw.c 引用到的通道 / 遮挡入口给最小桩：夹具不开遮挡，也不需要真实通道代际。
int rp_occl_want(void) { return 0; }
uint64_t rp_pass_gen(void) { return 0; }
