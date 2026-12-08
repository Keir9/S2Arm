#!/usr/bin/env python3
# 门禁手动：需要重编 rp_buf.c 副本并跑原生单测（python3 graphics/nvn/tests/gpu_pending_bloom_mutation_test.py）
# 【负对照开始】下面的变异体按设计跑红；反证输出到【负对照结束】为止
# 【负对照结束】
"""在途写池地址窗口 Bloom（rp_buf.c actr_bloom_*，Wave Q3）的点变异：
每个变异体在 build/ 下的副本里只重编 rp_buf.c 再链接，源码树不动。
  · t_gwp_bloom：池跨 16 MB 边界时两个桶都置位（写落在第二个桶、查询跨边界也不许漏）；
    其余池由 Bloom 直接排除；池增删后快照跟着换。t_gwp_seq 另测 >64 池表满。
  · 负对照：不置 Bloom / 判据反了 / Bloom 恒判有 / 表满不置满，四种都必须红。
用法：python3 gpu_pending_bloom_mutation_test.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from mut_red import red_exit   # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/gpu-pending-bloom-mutations'
OUT.mkdir(parents=True, exist_ok=True)
CC = os.environ.get('CC', 'cc')
BUF = 'graphics/nvn/replay/rp_buf.c'
TRUE_CROSS = 'rp_buf_gpu_pending(A + 0x8000 - 8, 16)'
REJECT = 'rp_gwp_bloom_rejects > r0'
OVERFLOW = 'rp_buf_gpu_pending((uint64_t)(uintptr_t)pools[0] + 128, 16)'

BUILD_LOOP = '        for (uint64_t b = b0; b <= b1; b++) bm |= actr_bloom_bit(b);'
REJECT_LOOP = '        for (uint64_t b = b0; b <= b1; b++) if (bm & actr_bloom_bit(b)) { may = 1; break; }'
BM_INIT = '    uint64_t bm = n < 0 ? ~0ull : 0;   // 表满说不清：Bloom 置满，一律交回原判定'
BM_STORE = '    __atomic_store_n(&g_actr_bloom, bm, __ATOMIC_RELAXED);'
REJECT_IF = '    if (!may) { __atomic_store_n(&rp_gwp_bloom_rejects,'

mutations = [
    ('不置 Bloom（一律判无）', [(BM_STORE, '    __atomic_store_n(&g_actr_bloom, 0, __ATOMIC_RELAXED);   // 变异：从不置位')], TRUE_CROSS),
    ('判据反了（有写反而排除）', [('    if (!may) { __atomic_store_n(&rp_gwp_bloom_rejects,', '    if (may) { __atomic_store_n(&rp_gwp_bloom_rejects,')], TRUE_CROSS),
    ('Bloom 恒判有（不排除）', [(REJECT_IF, '    if (0) { __atomic_store_n(&rp_gwp_bloom_rejects,')], REJECT),
    ('表满不置满', [(BM_INIT, '    uint64_t bm = 0;   // 变异：表满也置 0')], OVERFLOW),
]

others = ['graphics/nvn/tests/t_nvn_replay.c', 'graphics/nvn/tests/nvn_clear_view_unused.c',
          *('graphics/nvn/replay/' + x for x in ('rp_exec.c', 'rp_split.c', 'rp_copy_t2b.c', 'rp_clear_tex.c', 'rp_draw_tex.c', 'rp_state.c', 'rp_entry.c', 'rp_res.c', 'rp_pass.c', 'rp_present.c', 'rp_draw.c', 'nvn_unimpl.c')),
          'graphics/nvn/gfx/nvn/nvn_tex.c', 'graphics/nvn/gfx/tex/nvn_deswizzle.c']
flags = ['-O1', '-g', '-Wall', '-Wextra', '-Wno-unused-parameter', '-std=c11', '-D_DEFAULT_SOURCE', '-DS2A_TEST_TS_ALLOC', '-DS2A_GPU_LAND_TEST', '-DS2A_TEST_TREG_SCRUB',
         *('-I' + str(ROOT / x) for x in ('.', 'graphics/nvn/gfx/nvn', 'graphics/nvn/gfx/nvn/include', 'graphics/nvn/gfx/tex', 'graphics/nvn/replay'))]
link = subprocess.run([sys.executable, str(ROOT / 'tools/weak_link_decl.py'), 'flags', 'replay'], check=True, capture_output=True, text=True).stdout.split() if sys.platform == 'darwin' else []
objs = []


def run(name, code):
    d = OUT / name
    shutil.rmtree(d, ignore_errors=True); d.mkdir(parents=True)
    src = d / 'rp_buf.c'; src.write_text(code, encoding='utf-8')
    o = d / 'rp_buf.o'
    subprocess.run([CC, *flags, *(['-Werror'] if name == 'positive' else ['-w']), '-c', str(src), '-o', str(o)], check=True, cwd=ROOT)
    exe = d / 't'
    subprocess.run([CC, *objs, str(o), *link, '-lm', '-o', str(exe)], check=True, cwd=ROOT)
    return subprocess.run([str(exe), str(ROOT / 'docs/直连_Vulkan回放接线表.tsv')], capture_output=True, text=True, cwd=ROOT, timeout=180)


def main():
    for x in others:
        o = OUT / ('obj_%s.o' % Path(x).stem)
        subprocess.run([CC, *flags, '-Werror', '-c', str(ROOT / x), '-o', str(o)], check=True, cwd=ROOT)
        objs.append(str(o))
    src = (ROOT / BUF).read_text(encoding='utf-8')
    pos = run('positive', src)
    if pos.returncode:
        red_exit('正对照没过', pos)
    print('正对照：', [l for l in pos.stdout.splitlines() if '项检查' in l][-1:], flush=True)
    for i, (name, edits, want) in enumerate(mutations):
        code = src
        for old, new in edits:
            assert code.count(old) == 1, (name, '变异锚点', old[:60])
            code = code.replace(old, new)
        r = run('m%d' % i, code)
        out = r.stdout + r.stderr
        if r.returncode == 0:
            raise SystemExit(name + '：变异体居然通过了')
        wants = (want,) if isinstance(want, str) else tuple(want)
        seen = next((w for w in wants if w in out), None)
        if seen is None:
            reds = [l for l in out.splitlines() if '【红】' in l]
            raise SystemExit('%s：红在别处，期望含 %r\n%s' % (name, wants, '\n'.join(reds[:6])))
        print('  %s：已拦住（红在「%s」）' % (name, seen), flush=True)
    print('PASS: 在途写池 Bloom 共 %d 个变异体全部被单测拦住' % len(mutations))


main()
