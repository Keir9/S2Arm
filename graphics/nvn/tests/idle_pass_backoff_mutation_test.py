#!/usr/bin/env python3
"""显卡空闲通道中交段的指数退避（rp_exec.c sub_split_pass，Wave O 后续）点变异：
每个变异体在 build/ 下的副本里只重编 rp_exec.c 再链接，源码树不动。
  · t_split_pass_backoff：同一提交里每交一段就做完，64 / 192 / 448 / 960 各切一次，满 4 次后不再切，最后一段 2064。
  · 负对照：去掉上限 / 不按次数退避 / 不重置计数 / 切了不计数，四种都必须红。
用法：python3 idle_pass_backoff_mutation_test.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from mut_red import red_exit   # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/idle-pass-backoff-mutations'
OUT.mkdir(parents=True, exist_ok=True)
CC = os.environ.get('CC', 'cc')
EXEC = 'graphics/nvn/replay/rp_exec.c'
CDS = 'g_cd[0] == 64 && g_cd[1] == 192 && g_cd[2] == 448 && g_cd[3] == 960 && g_cd[4] == 2064'
MAXCHK = 'g_idle_pass_cuts >= rp_split_idle_pass_max'
EFF = 'const uint64_t eff_thr = (uint64_t)thr << (g_idle_pass_cuts < 6 ? g_idle_pass_cuts : 6);'
RESET = 'g_cidle_placeholder'
INCR = 'g_split_base = nd; pf_add(RP_PERF_SPLIT_PASS, 1); g_idle_pass_cuts++;'

mutations = [
    ('去掉上限', [(MAXCHK, '0   /* 变异：不限次数 */')], CDS),
    ('不按次数退避', [(EFF, 'const uint64_t eff_thr = (uint64_t)thr;   // 变异：不退避')], CDS),
    ('不重置计数', [('g_pass_cuts = g_idle_pass_cuts = 0;', 'g_pass_cuts = 0;   // 变异：空闲交段计数不重置')], CDS),
    ('切了不计数', [(INCR, 'g_split_base = nd; pf_add(RP_PERF_SPLIT_PASS, 1);   // 变异：不计数')], CDS),
]

others = ['graphics/nvn/tests/t_nvn_replay.c', 'graphics/nvn/tests/nvn_clear_view_unused.c',
          *('graphics/nvn/replay/' + x for x in ('rp_split.c', 'rp_copy_t2b.c', 'rp_clear_tex.c', 'rp_draw_tex.c', 'rp_state.c', 'rp_entry.c', 'rp_res.c', 'rp_buf.c', 'rp_pass.c', 'rp_present.c', 'rp_draw.c', 'nvn_unimpl.c')),
          'graphics/nvn/gfx/nvn/nvn_tex.c', 'graphics/nvn/gfx/tex/nvn_deswizzle.c']
flags = ['-O1', '-g', '-Wall', '-Wextra', '-Wno-unused-parameter', '-std=c11', '-D_DEFAULT_SOURCE', '-DS2A_TEST_TS_ALLOC', '-DS2A_GPU_LAND_TEST', '-DS2A_TEST_TREG_SCRUB',
         *('-I' + str(ROOT / x) for x in ('.', 'graphics/nvn/gfx/nvn', 'graphics/nvn/gfx/nvn/include', 'graphics/nvn/gfx/tex', 'graphics/nvn/replay'))]
link = subprocess.run([sys.executable, str(ROOT / 'tools/weak_link_decl.py'), 'flags', 'replay'], check=True, capture_output=True, text=True).stdout.split() if sys.platform == 'darwin' else []
objs = []


def run(name, code):
    d = OUT / name
    shutil.rmtree(d, ignore_errors=True); d.mkdir(parents=True)
    src = d / 'rp_exec.c'; src.write_text(code, encoding='utf-8')
    o = d / 'rp_exec.o'
    subprocess.run([CC, *flags, *(['-Werror'] if name == 'positive' else ['-w']), '-c', str(src), '-o', str(o)], check=True, cwd=ROOT)
    exe = d / 't'
    subprocess.run([CC, *objs, str(o), *link, '-lm', '-o', str(exe)], check=True, cwd=ROOT)
    return subprocess.run([str(exe), str(ROOT / 'docs/直连_Vulkan回放接线表.tsv')], capture_output=True, text=True, cwd=ROOT, timeout=180)


def main():
    for x in others:
        o = OUT / ('obj_%s.o' % Path(x).stem)
        subprocess.run([CC, *flags, '-Werror', '-c', str(ROOT / x), '-o', str(o)], check=True, cwd=ROOT)
        objs.append(str(o))
    src = (ROOT / EXEC).read_text(encoding='utf-8')
    pos = run('positive', src)
    if pos.returncode:
        red_exit('正对照没过', pos)
    print('正对照：', [l for l in pos.stdout.splitlines() if '项检查' in l or 'split-idle backoff' in l][-2:], flush=True)
    for i, (name, edits, want) in enumerate(mutations):
        code = src
        for old, new in edits:
            assert code.count(old) == 1, (name, '变异锚点', old[:70])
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
    print('PASS: 空闲交段指数退避共 %d 个变异体全部被单测拦住' % len(mutations))


main()
