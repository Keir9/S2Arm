#!/usr/bin/env python3
# 门禁手动：需要 Vulkan 容器（android/tests/vk/run.sh --dq-pass-batch）
"""DQ pass 外层有界批的负对照。
① 撤掉 16 KB 水位自动刷 → 超水位后暂存不释放；
② 内层 dq_batch_end 也立刻刷 → 嵌套结束就把记录发布。
两个都必须被 t_dq_pass_batch 拦住。
用法：python3 android/tests/vk/dq_pass_batch_mutation_test.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
INC = ROOT / 'android/native/nvn/nvn_vk_dq.inc'
RUN = ROOT / 'android/tests/vk/run.sh'
MUTATIONS = [
    ('撤掉 16KB 水位刷', '    if (s->len && s->len + need > DQ_STAGE_FLUSH) dq_batch_flush();',
     '    if (0) dq_batch_flush();', 'DQ pass batch: 超 16 KB 水位'),
    ('内层结束也刷', '    if (--s->depth) return;\n    dq_batch_flush();',
     '    --s->depth;\n    dq_batch_flush();', 'DQ pass batch: 内层结束不刷'),
]


def run():
    return subprocess.run(['bash', str(RUN), '--dq-pass-batch'], cwd=ROOT,
                          capture_output=True, text=True, timeout=300,
                          env={**os.environ, 'S2A_TEST_NVK_DQ': '1'})


def main():
    src = INC.read_text(encoding='utf-8')
    try:
        print('【负对照开始】', flush=True)
        for name, old, new, want in MUTATIONS:
            if src.count(old) != 1:
                sys.exit('%s：变异锚点数量不对（%d）' % (name, src.count(old)))
            INC.write_text(src.replace(old, new), encoding='utf-8')
            try:
                r = run()
            finally:
                INC.write_text(src, encoding='utf-8')
            out = r.stdout + r.stderr
            if r.returncode == 0:
                sys.exit(name + '：变异体居然通过了')
            if want not in out:
                sys.exit('%s：红了但不在预期断言（期望 %r）\n%s' % (name, want, out[-2000:]))
            print('  %s：已拦住（红在「%s」）' % (name, want), flush=True)
        print('【负对照结束】', flush=True)
    finally:
        INC.write_text(src, encoding='utf-8')
    print('PASS: DQ pass 有界批共 %d 个变异体被单测拦住' % len(MUTATIONS))


main()
