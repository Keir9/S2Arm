#!/usr/bin/env python3
# 门禁手动：需要 Vulkan 容器（android/tests/vk/run.sh --dyn-gen-only）
"""pass_begin 不再全量 es_reset 的负对照。
在 nvn_gpu_pass_begin 里重新插入 es_reset(ch)，C85 ⑤ 新通道必须重新
发出管线/视口/裁剪/混合/模板/偏移/顶点/索引，计数断言红。
用法：python3 android/tests/vk/pass_state_mutation_test.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SRC = ROOT / 'android/native/nvn/backend_vulkan.c'
RUN = ROOT / 'android/tests/vk/run.sh'
ANCHOR = 'void nvn_gpu_pass_begin(nvn_gpu_cmd ch, const nvn_gpu_pass_desc *d) { pass_begin_held(ch, d, 0); }'
MUT = 'void nvn_gpu_pass_begin(nvn_gpu_cmd ch, const nvn_gpu_pass_desc *d) { es_reset((struct nvn_gpu_cmd_s *)ch); pass_begin_held(ch, d, 0); }'


def main():
    src = SRC.read_text(encoding='utf-8')
    if src.count(ANCHOR) != 1:
        sys.exit('pass_begin 变异锚点数量不对：%d' % src.count(ANCHOR))
    try:
        SRC.write_text(src.replace(ANCHOR, MUT), encoding='utf-8')
        print('【负对照开始】', flush=True)
        r = subprocess.run(['bash', str(RUN), '--dyn-gen-only'], cwd=ROOT,
                           capture_output=True, text=True, timeout=300, env={**os.environ})
        out = r.stdout + r.stderr
        if r.returncode == 0:
            sys.exit('pass_begin 变异体居然通过了')
        if 'C85 ⑤' not in out:
            sys.exit('红了但不在 C85 ⑤ 断言：\n' + out[-2000:])
        print('  pass_begin 恢复全量 reset：已拦住（红在「C85 ⑤」）', flush=True)
        print('【负对照结束】', flush=True)
    finally:
        SRC.write_text(src, encoding='utf-8')
    print('PASS: pass_begin 状态保留 1 个变异体被单测拦住')


main()
