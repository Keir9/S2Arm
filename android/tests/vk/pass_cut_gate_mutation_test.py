#!/usr/bin/env python3
# 门禁手动：需要 Vulkan 容器（android/tests/vk/run.sh --pass-cut-gate），由 heavy privilege 3 跑
"""纯 android 通道中间交段安全门（backend_vulkan.c nvn_gpu_cmd_pass_cut_ok）的负对照：
每个变异体临时改 repo 里的 backend_vulkan.c，跑 android/tests/vk/run.sh --pass-cut-gate，
期望红；跑完一定还原源码（finally）。
  · 通道没开 / 已收不交；单采样颜色 / 深度 / 模板可交；多重采样不交。
  · 变异：去掉 pass_samples 检查（多重采样也放行）、去掉 in_pass 检查（通道外也放行）。
用法：python3 android/tests/vk/pass_cut_gate_mutation_test.py
"""
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SRC = ROOT / 'android/native/nvn/backend_vulkan.c'
RUN = ROOT / 'android/tests/vk/run.sh'
BACKUP = ROOT / 'build/pass_cut_gate_backend_vulkan.c.bak'

MUTATIONS = [
    ('去掉多重采样检查', '    if (c->pass_samples > 1) return 0;   // 任一带多重采样附件（颜色 / 深度 / 模板统一记在 pass_samples）',
     '    /* 变异：多重采样也放行 */'),
    ('去掉通道检查', 'int nvn_gpu_cmd_pass_cut_ok(nvn_gpu_cmd ch) {\n    struct nvn_gpu_cmd_s *c = ch;\n    if (!c || !c->in_pass || !rc_is(c->sticky, NVN_GPU_OK)) return 0;',
     'int nvn_gpu_cmd_pass_cut_ok(nvn_gpu_cmd ch) {\n    struct nvn_gpu_cmd_s *c = ch;\n    if (!c || !rc_is(c->sticky, NVN_GPU_OK)) return 0;   // 变异：通道外也放行'),
]


def run_gate():
    r = subprocess.run(['bash', str(RUN), '--pass-cut-gate'], cwd=ROOT, capture_output=True, text=True, timeout=300)
    return r


def main():
    src = SRC.read_text(encoding='utf-8')
    BACKUP.parent.mkdir(parents=True, exist_ok=True)
    try:
        pos = run_gate()
        if pos.returncode != 0:
            sys.exit('正对照没过\n' + (pos.stdout + pos.stderr)[-1200:])
        print('正对照：绿', flush=True)
        print('【负对照开始】', flush=True)
        for name, old, new in MUTATIONS:
            assert src.count(old) == 1, (name, '变异锚点', old[:60])
            SRC.write_text(src.replace(old, new), encoding='utf-8')
            try:
                r = run_gate()
            finally:
                SRC.write_text(src, encoding='utf-8')
            out = r.stdout + r.stderr
            if r.returncode == 0:
                sys.exit(name + '：变异体居然通过了')
            if 'PASS_CUT_GATE failures=' not in out or 'failures=0' in out:
                sys.exit('%s：红了但不是安全门断言（末尾：%s）' % (name, out[-600:]))
            print('  %s：已拦住' % name, flush=True)
        print('【负对照结束】', flush=True)
    finally:
        SRC.write_text(src, encoding='utf-8')
    print('PASS: 通道中间交段安全门共 %d 个变异体全部被单测拦住' % len(MUTATIONS))


main()
