#!/usr/bin/env python3
# 【负对照开始】下面的变异体按设计跑红；反证输出到【负对照结束】为止
# 【负对照结束】
"""段内切片表 256 组 × 2 路（rp_draw.c slc_get_x，Wave P2）的点变异：
每个变异体在 build/ 下的副本里只重编 rp_draw.c 再链接，源码树不动。
  · t_slc_2way：同组两个不同 UBO 键交替 A B A B → 第三/四笔各命中一路；改 A 之后 A 重新暂存、B 仍命中。
  · 负对照：退成 1 路直接映射 / 只查第一路 / 写后不失效 / 不认写记号回挂，四种都必须红在命中或暂存字节上。
用法：python3 slc_2way_mutation_test.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from mut_red import red_exit   # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/slc-2way-mutations'
OUT.mkdir(parents=True, exist_ok=True)
CC = os.environ.get('CC', 'cc')
DRAW = 'graphics/nvn/replay/rp_draw.c'
HIT = 'pf[RP_PERF_BIND_SLICE_HIT] == 3'
STAGED = 'pf[RP_PERF_UBO_STAGED_B] == 192'

STORE_NEW = '''    } else if (!g_slc[set][0].used) way = 0;
    else if (!g_slc[set][1].used) way = 1;
    else way = g_slc_lru[set];'''
GEN_HIT = '        if (stable ? e->gen == UINT64_MAX : e->gen == rp_cpu_write_gen) {'
WMARK_HIT = '        if (!stable && genv && e->wmark && src && !rp_write_touched(e->wmark, (uint64_t)(uintptr_t)src, (uint32_t)k1)) {'

mutations = [
    ('退成 1 路直接映射', [(STORE_NEW, '''    } else if (!g_slc[set][0].used) way = 0;
    else way = 0;   // 变异：两个键都挤第 0 路''')], HIT),
    ('只查第一路', [('    for (int w = 0; w < SLC_WAYS; w++) if (slc_key_same(', '    for (int w = 0; w < 1; w++) if (slc_key_same(')], HIT),
    ('写后不看写代号', [(GEN_HIT, '        if (stable ? e->gen == UINT64_MAX : 1) {')], (HIT, STAGED)),
    ('不认写记号回挂', [(WMARK_HIT, '        if (0) {')], (HIT, STAGED)),
]

others = ['graphics/nvn/tests/t_nvn_replay.c', 'graphics/nvn/tests/nvn_clear_view_unused.c',
          *('graphics/nvn/replay/' + x for x in ('rp_exec.c', 'rp_split.c', 'rp_copy_t2b.c', 'rp_clear_tex.c', 'rp_draw_tex.c', 'rp_state.c', 'rp_entry.c', 'rp_res.c', 'rp_buf.c', 'rp_pass.c', 'rp_present.c', 'nvn_unimpl.c')),
          'graphics/nvn/gfx/nvn/nvn_tex.c', 'graphics/nvn/gfx/tex/nvn_deswizzle.c']
flags = ['-O1', '-g', '-Wall', '-Wextra', '-Wno-unused-parameter', '-std=c11', '-D_DEFAULT_SOURCE', '-DS2A_TEST_TS_ALLOC', '-DS2A_GPU_LAND_TEST', '-DS2A_TEST_TREG_SCRUB',
         *('-I' + str(ROOT / x) for x in ('.', 'graphics/nvn/gfx/nvn', 'graphics/nvn/gfx/nvn/include', 'graphics/nvn/gfx/tex', 'graphics/nvn/replay'))]
link = subprocess.run([sys.executable, str(ROOT / 'tools/weak_link_decl.py'), 'flags', 'replay'], check=True, capture_output=True, text=True).stdout.split() if sys.platform == 'darwin' else []
objs = []


def run(name, code):
    d = OUT / name
    shutil.rmtree(d, ignore_errors=True); d.mkdir(parents=True)
    src = d / 'rp_draw.c'; src.write_text(code, encoding='utf-8')
    o = d / 'rp_draw.o'
    subprocess.run([CC, *flags, *(['-Werror'] if name == 'positive' else ['-w']), '-c', str(src), '-o', str(o)], check=True, cwd=ROOT)
    exe = d / 't'
    subprocess.run([CC, *objs, str(o), *link, '-lm', '-o', str(exe)], check=True, cwd=ROOT)
    return subprocess.run([str(exe), str(ROOT / 'docs/直连_Vulkan回放接线表.tsv')], capture_output=True, text=True, cwd=ROOT, timeout=180)


def main():
    for x in others:
        o = OUT / ('obj_%s.o' % Path(x).stem)
        subprocess.run([CC, *flags, '-Werror', '-c', str(ROOT / x), '-o', str(o)], check=True, cwd=ROOT)
        objs.append(str(o))
    src = (ROOT / DRAW).read_text(encoding='utf-8')
    pos = run('positive', src)
    if pos.returncode:
        red_exit('正对照没过', pos)
    print('正对照：', [l for l in pos.stdout.splitlines() if '项检查' in l or 'slc 2way' in l][-2:], flush=True)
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
    print('PASS: 段内切片表 256×2 共 %d 个变异体全部被单测拦住' % len(mutations))


main()
