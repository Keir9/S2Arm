#!/usr/bin/env python3
# 门禁手动：需要 Vulkan 容器（android/tests/vk/run.sh --dyn-gen-only）
"""动态状态代际 / 顶点流位图的冗余状态计数负对照。
① 顶点流位图不再置位 → C85 ① 的顶点缓冲录制次数少 1；
② set_dyn 不再推进代际 → C85 ②b 改模板参考值后不重发，模板次数少 1。
用法：python3 android/tests/vk/dyn_gen_mutation_test.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SRC = ROOT / 'android/native/nvn/backend_vulkan.c'
RUN = ROOT / 'android/tests/vk/run.sh'
MUTATIONS = [
    ('顶点流位图不置位', 'if (bh) c->vbuf_mask |= (uint16_t)(1u << stream);', 'if (0) c->vbuf_mask |= (uint16_t)(1u << stream);',
     'C85 ① 两笔相同'),
    ('set_dyn 不推进代际', '    c->dyn_gen++;', '    /* 变异：不推进代际 */',
     'C85 ②b 只改模板参考值'),
]


def run():
    r = subprocess.run(['bash', str(RUN), '--dyn-gen-only'], cwd=ROOT,
                       capture_output=True, text=True, timeout=300,
                       env={**os.environ})
    return r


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
    print('PASS: 动态状态代际 / 顶点流位图共 %d 个变异体被单测拦住' % len(MUTATIONS))


main()
