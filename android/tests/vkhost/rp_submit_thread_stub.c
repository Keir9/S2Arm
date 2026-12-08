// SPDX-License-Identifier: MIT
// 宿主夹具的提交线程身份桩：rp_draw.c 走 rp_submit_thread.h 的内联判定，
// 真实定义在 rp_exec.c（整份回放主循环，夹具不链）。夹具里没有提交线程，
// g_sub_tp 恒 0 即「不在提交线程上」。
#include <stdatomic.h>
#include <stdint.h>

_Atomic uintptr_t g_sub_tp;
