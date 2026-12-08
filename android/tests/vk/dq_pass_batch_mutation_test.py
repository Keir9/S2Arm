#!/usr/bin/env python3
# 门禁手动：需要 Vulkan 容器（android/tests/vk/run.sh --dq-pass-batch）
"""DQ pass 外层有界批的负对照。

每项只改一份临时源码副本（S2A_VK_BACKEND_SRC + 临时 nvn_vk_dq.inc），
不碰跟踪文件，可与同树其它构建并发：
① 撤掉 16 KB 水位自动刷 → 超水位后暂存不释放；
② 内层 dq_batch_end 也立刻刷 → 嵌套结束就把记录发布；
③ 移交完成线程前不强制发布 → 失败 commit 后生产者 TLS 仍有旧记录；
④ abort 不收外批 → abort 后 depth/len 不归零；
⑤ 重开失败早退不收外批 → depth 留到下一次 pass_end；
⑥ 异线程 close 不终止静止生产者 TLS → close 后仍有未发布记录。
用法：python3 android/tests/vk/dq_pass_batch_mutation_test.py
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
DQ = ROOT / 'android/native/nvn/nvn_vk_dq.inc'
BACKEND = ROOT / 'android/native/nvn/backend_vulkan.c'
RUN = ROOT / 'android/tests/vk/run.sh'

MUTATIONS = [
    ('撤掉 16KB 水位刷', 'inc',
     '    if (s->len && s->len + need > DQ_STAGE_FLUSH) dq_batch_flush();   // 有界合批：大 pass 中途也让录制线程开工',
     '    if (0) dq_batch_flush();',
     'DQ pass batch: 超 16 KB 水位'),
    ('内层结束也刷', 'inc',
     '    if (--s->depth) return;\n    dq_batch_flush();',
     '    --s->depth;\n    dq_batch_flush();',
     'DQ pass batch: 内层结束不刷'),
    ('移交前不发布', 'backend',
     '''static void dq_pass_batch_handoff(struct nvn_gpu_cmd_s *c) {
    dq_pass_batch_drop(c);
    dq_batch_flush_force();
}''',
     '''static void dq_pass_batch_handoff(struct nvn_gpu_cmd_s *c) {
    dq_pass_batch_drop(c);
}''',
     'DQ real commit: 移交后生产者 TLS 期望归零'),
    ('abort 不收外批', 'backend',
     '''    if (owned) {   // 同线程 abort（契约：一个 cmd 只在一个线程上编码）：先收外批并发布，再销毁
        dq_pass_batch_handoff(c);
        finish_cmd(c, 0);''',
     '''    if (owned) {
        finish_cmd(c, 0);''',
     'DQ real abort: abort 后 TLS 期望归零'),
    ('重开失败不收外批', 'backend',
     '''    if (g_dq_test_reopen_fail) {   // 用例：重开失败必须收掉外批，不能把 depth 留给下一次 pass_end
        dq_pass_batch_drop(c);''',
     '''    if (g_dq_test_reopen_fail) {
''',
     'DQ real reopen: 失败早退后 depth 期望 0'),
    ('close 不终止静止生产者', 'backend',
     '    dq_stage_close_all();',
     '    /* close 负控：不终止静止生产者 TLS */',
     'DQ real close: close 后生产者 TLS 期望归零'),
]


def run_with(backend_src):
    env = {**os.environ, 'S2A_VK_BACKEND_SRC': str(backend_src)}
    return subprocess.run(['bash', str(RUN), '--dq-pass-batch'], cwd=ROOT,
                          capture_output=True, text=True, timeout=300, env=env)


def main():
    backend_orig = BACKEND.read_text(encoding='utf-8')
    dq_orig = DQ.read_text(encoding='utf-8')
    print('【负对照开始】', flush=True)
    try:
        for name, target, old, new, want in MUTATIONS:
            src = dq_orig if target == 'inc' else backend_orig
            if src.count(old) != 1:
                sys.exit('%s：变异锚点数量不对（%d）' % (name, src.count(old)))
            with tempfile.TemporaryDirectory(prefix='s2a-dq-neg-') as td:
                td = Path(td)
                backend_text = backend_orig
                if target == 'inc':
                    inc = td / 'nvn_vk_dq.inc'
                    inc.write_text(src.replace(old, new), encoding='utf-8')
                    anchor = '#include "nvn_vk_dq.inc"'
                    if backend_text.count(anchor) != 1:
                        sys.exit('%s：include 锚点数量不对' % name)
                    backend_text = backend_text.replace(anchor, '#include "%s"' % inc)
                else:
                    backend_text = src.replace(old, new)
                variant = td / 'backend_vulkan.c'
                variant.write_text(backend_text, encoding='utf-8')
                r = run_with(variant)
            out = r.stdout + r.stderr
            if r.returncode == 0:
                sys.exit(name + '：变异体居然通过了')
            if want not in out:
                sys.exit('%s：红了但不在预期断言（期望 %r）\n%s' % (name, want, out[-3000:]))
            print('  %s：已拦住（红在「%s」）' % (name, want), flush=True)
    finally:
        pass
    print('【负对照结束】', flush=True)
    print('PASS: DQ pass 有界批共 %d 个变异体被单测拦住' % len(MUTATIONS))


main()
