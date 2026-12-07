// SPDX-License-Identifier: Apache-2.0
// 「本线程正持提交锁在回放里」的判定：回放核心各文件的线程内热数据据此走普通全局，不再解析 TLS 描述符。
#pragma once
#include <stdint.h>
#include <pthread.h>
#include <stdatomic.h>

// 提交入口（rp_exec.c nvn_be_submit）写、退出清零；值 = 线程号 | 1，0 永远不匹配（线程号按对齐至少 4 字节）。
// 身份：Android arm64 用线程指针（编译成一条 mrs，没有 pthread_self 函数调用）；Darwin 的
// __builtin_thread_pointer() 在所有线程上返回同一个值（实测 0x1004），不能拿来认线程，仍用 pthread_self()。
extern _Atomic uintptr_t g_sub_tp;
#if defined(__ANDROID__) && defined(__aarch64__)
#define RP_THREAD_ID() ((uintptr_t)__builtin_thread_pointer())
#else
#define RP_THREAD_ID() ((uintptr_t)pthread_self())
#endif
static inline int rp_on_submit_thread(void) {
    return atomic_load_explicit(&g_sub_tp, memory_order_relaxed) == (RP_THREAD_ID() | 1u);
}
