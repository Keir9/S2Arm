// SPDX-License-Identifier: Apache-2.0
// 开关 nvk_sync_lag（跨帧重叠档，回放层 rp_exec.c nvn_be_wait 的语义：0 旧行为真等 / 1 一次提交在飞 / 2 诊断一律不等 /
//   3 每帧一次额度 / 4 数据相关 / 6 有界跨帧重叠）的缺省值只在这里一处。读它的地方一律经 nvk_sync_lag()：
//   回放层的重叠档、回放层的「每帧一次额度」、后端 nvk_mem_cached 的缺省（重叠开着时主机可见缓冲走 HOST_CACHED）。
//   以前三处各写一个缺省（回放 6、另两处 0），后端那条「跟随重叠档」在缺省配置下从没生效。
//   S2Harmony 的宿主单测 android/tests/nvk_sync_lag_source_test.sh 核「只此一处读这个开关」；S2Arm 没有这个测试（见下一行的例外）。
//   S2Arm 的安卓后端（backend_vulkan.c nvk_mem_cached）还按自己的缺省 0 现读，不跟这里：改成跟随会让安卓缺省走 HOST_CACHED，要安卓真机证据再接。
#ifndef NVK_SYNC_LAG_H
#define NVK_SYNC_LAG_H
#include "nvn_plat.h"
// 缺省分端：鸿蒙 6（有界跨帧重叠，ADR-015）；安卓保持 S2Arm 现值 1（回放层原缺省），待安卓真机证据再开 6
#if defined(__OHOS__)
#define NVK_SYNC_LAG_DEFAULT 6
#else
#define NVK_SYNC_LAG_DEFAULT 1
#endif
static inline int nvk_sync_lag(void) {
    static int v = -1;
    if (v < 0) v = nvn_plat_flag("nvk_sync_lag", NVK_SYNC_LAG_DEFAULT);
    return v;
}
#endif
