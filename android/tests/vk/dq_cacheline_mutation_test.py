#!/usr/bin/env python3
# 门禁手动：需要 Vulkan 容器（android/tests/vk/run.sh --land-readback）
"""DQ 热变量 64B cacheline 隔离的负对照。
把 g_dq_pub 的 _Alignas(64) 降成 _Alignas(8)，t_dq_hot_addrs 必须红在
「热变量只隔…字节」上。
用法：python3 android/tests/vk/dq_cacheline_mutation_test.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
INC = ROOT / 'android/native/nvn/nvn_vk_dq.inc'
RUN = ROOT / 'android/tests/vk/run.sh'
ANCHOR = '_Alignas(64) static _Atomic uint64_t g_dq_pub;'
MUT = '_Alignas(8) static _Atomic uint64_t g_dq_pub;'


def main():
    src = INC.read_text(encoding='utf-8')
    if src.count(ANCHOR) != 1:
        sys.exit('cacheline 变异锚点数量不对：%d' % src.count(ANCHOR))
    try:
        INC.write_text(src.replace(ANCHOR, MUT), encoding='utf-8')
        print('【负对照开始】', flush=True)
        r = subprocess.run(['bash', str(RUN), '--land-readback'], cwd=ROOT,
                           capture_output=True, text=True, timeout=300,
                           env={**os.environ, 'S2A_TEST_NVK_DQ': '1'})
        out = r.stdout + r.stderr
        if r.returncode == 0:
            sys.exit('cacheline 变异体居然通过了')
        if 'DQ cacheline: 热变量' not in out:
            sys.exit('红了但不在 cacheline 断言：\n' + out[-2000:])
        print('  g_dq_pub 回退到 8B 对齐：已拦住（红在「DQ cacheline: 热变量」）', flush=True)
        print('【负对照结束】', flush=True)
    finally:
        INC.write_text(src, encoding='utf-8')
    print('PASS: DQ 热变量 cacheline 隔离 1 个变异体被单测拦住')


main()
