#!/usr/bin/env python3
# 门禁手动：需要 Vulkan 容器（android/tests/vk/run.sh --land-readback，DQ=1）
"""DQ 收批落环（整批一次预留 / 尾 wrap / 16B 对齐）的点变异。
把「尾上放不下就写 OP_WRAP 跳到 0」改成永不 wrap，t_backend_vk 的
t_dq_ring_place 必须红在尾 wrap 断言上。
用法：python3 android/tests/vk/dq_batch_reserve_mutation_test.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
INC = ROOT / 'android/native/nvn/nvn_vk_dq.inc'
RUN = ROOT / 'android/tests/vk/run.sh'
ANCHOR = '    if (off + len > ring_size) {'
MUT = '    if (0) {   // 变异：永不 wrap'


def main():
    src = INC.read_text(encoding='utf-8')
    if src.count(ANCHOR) != 1:
        sys.exit('DQ 落环变异锚点数量不对：%d' % src.count(ANCHOR))
    try:
        INC.write_text(src.replace(ANCHOR, MUT), encoding='utf-8')
        print('【负对照开始】', flush=True)
        r = subprocess.run(['bash', str(RUN), '--land-readback'], cwd=ROOT,
                           capture_output=True, text=True, timeout=300,
                           env={**os.environ, 'S2A_TEST_NVK_DQ': '1'})
        out = r.stdout + r.stderr
        if r.returncode == 0:
            sys.exit('尾 wrap 变异体居然通过了')
        if 'DQ ring: 尾 wrap' not in out:
            sys.exit('红了但不在尾 wrap 断言：\n' + out[-2000:])
        print('  尾 wrap 不跳环：已拦住（红在「DQ ring: 尾 wrap」）', flush=True)
        print('【负对照结束】', flush=True)
    finally:
        INC.write_text(src, encoding='utf-8')
    print('PASS: DQ 收批落环 1 个变异体被单测拦住')


main()
