#!/usr/bin/env python3
# 门禁手动：需要 Vulkan 容器（android/tests/vk/run.sh --dyn-gen-only）
"""模板字段级去重 / FRONT_AND_BACK 合并的负对照。
① 撤掉「前后两面值相同就合并」→ C85 ②c 期望 1 条合并，实际 2 条；
② 强制两面都当作变化 → C85 ②b 只改前面参考值时期望 1 条，实际 2 条。
用法：python3 android/tests/vk/stencil_field_mutation_test.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SRC = ROOT / 'android/native/nvn/backend_vulkan.c'
RUN = ROOT / 'android/tests/vk/run.sh'
MUTATIONS = [
    ('撤掉前后相同合并', '            if (fv == bv) stencil_emit(c->cb, VK_STENCIL_FACE_FRONT_AND_BACK, k, fv);',
     '            if (0) stencil_emit(c->cb, VK_STENCIL_FACE_FRONT_AND_BACK, k, fv);', 'C85 ②c'),
    ('两面都当作变化',
     '            const int fc = !c->es.st_ok || c->es.st[0][k] != fv;\n            const int bc = !c->es.st_ok || c->es.st[1][k] != bv;',
     '            const int fc = 1;\n            const int bc = 1;', 'C85 ②b'),
]


def run():
    return subprocess.run(['bash', str(RUN), '--dyn-gen-only'], cwd=ROOT,
                          capture_output=True, text=True, timeout=300, env={**os.environ})


def main():
    src = SRC.read_text(encoding='utf-8')
    try:
        print('【负对照开始】', flush=True)
        for name, old, new, want in MUTATIONS:
            if src.count(old) != 1:
                sys.exit('%s：变异锚点数量不对（%d）' % (name, src.count(old)))
            SRC.write_text(src.replace(old, new), encoding='utf-8')
            try:
                r = run()
            finally:
                SRC.write_text(src, encoding='utf-8')
            out = r.stdout + r.stderr
            if r.returncode == 0:
                sys.exit(name + '：变异体居然通过了')
            if want not in out:
                sys.exit('%s：红了但不在预期断言（期望 %r）\n%s' % (name, want, out[-2000:]))
            print('  %s：已拦住（红在「%s」）' % (name, want), flush=True)
        print('【负对照结束】', flush=True)
    finally:
        SRC.write_text(src, encoding='utf-8')
    print('PASS: 模板字段级去重 / 合并共 %d 个变异体被单测拦住' % len(MUTATIONS))


main()
