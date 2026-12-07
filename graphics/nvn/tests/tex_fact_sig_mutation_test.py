#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors

"""贴图事实签名内容备忘的点变异。

正对照：t_nvn_res 整套绿。每个变异体在 build/ 下的副本里重编 rp_res.c：
备忘少比 handles / reg_gen / 池基址，t_res_tex_fact_sig 的对应断言必须红。
源码树不动。

用法：python3 tex_fact_sig_mutation_test.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from mut_red import red_exit   # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/tex-fact-sig-mutations'
OUT.mkdir(parents=True, exist_ok=True)
CC = os.environ.get('CC', 'cc')
RES = 'graphics/nvn/replay/rp_res.c'
CORE = [*('graphics/nvn/replay/' + x for x in (
    'rp_exec.c', 'rp_copy_t2b.c', 'rp_clear_tex.c', 'rp_draw_tex.c', 'rp_state.c', 'rp_entry.c',
    'rp_res.c', 'rp_buf.c', 'rp_pass.c', 'rp_present.c', 'rp_draw.c', 'rp_split.c', 'nvn_unimpl.c')),
    'graphics/nvn/gfx/nvn/nvn_tex.c', 'graphics/nvn/gfx/tex/nvn_deswizzle.c']
TESTS = ['graphics/nvn/tests/t_nvn_res.c', 'graphics/nvn/tests/nvn_clear_view_unused.c']
FLAGS = ['-O1', '-g', '-Wall', '-Wextra', '-std=c11', '-D_DEFAULT_SOURCE',
         '-DS2A_TEST_TS_ALLOC', '-DS2A_GPU_LAND_TEST', '-DS2A_TEST_TREG_SCRUB', '-DS2A_TEST_SEL_MEMO',
         *('-I' + str(ROOT / x) for x in ('.', 'graphics/nvn/gfx/nvn', 'graphics/nvn/gfx/nvn/include',
                                          'graphics/nvn/gfx/tex', 'graphics/nvn/replay'))]
LINK = subprocess.run([sys.executable, str(ROOT / 'tools/weak_link_decl.py'), 'flags', 'replay'],
                      check=True, capture_output=True, text=True).stdout.split() if sys.platform == 'darwin' else []
BASE = OUT / 'base'
BASE.mkdir(exist_ok=True)
OBJ = {}

HIT = 'if (m->used && m->h1 == h1 && m->h2 == h2 && m->n == n && m->base == tex_base && m->pool == tex_pool_n && m->reg_gen == rg0 && rp_tex_reg_gen() == rg0) return m->sig;'
MUTANTS = [
    ('备忘不比 handles 摘要（并强制同格）', [('m->h1 == h1 && m->h2 == h2 && ', ''), ('& (TEX_SIG_MEMO_N - 1)', '& 0')]),
    ('备忘不比 reg_gen', [('m->reg_gen == rg0 && rp_tex_reg_gen() == rg0', '1')]),
    ('备忘不比池基址', [('m->pool == tex_pool_n && ', '')]),
]


def build_base():
    for x in [*CORE, *TESTS]:
        o = BASE / (Path(x).stem + '.o')
        subprocess.run([CC, *FLAGS, '-Werror', '-c', str(ROOT / x), '-o', str(o)], check=True, cwd=ROOT)
        OBJ[x] = str(o)


def run(name, code):
    d = OUT / name
    shutil.rmtree(d, ignore_errors=True); d.mkdir(parents=True)
    src = d / 'rp_res.c'; src.write_text(code, encoding='utf-8')
    o = d / 'rp_res.o'
    subprocess.run([CC, *FLAGS, '-w', '-c', str(src), '-o', str(o)], check=True, cwd=ROOT)
    exe = d / 't'
    parts = [v for k, v in OBJ.items() if k != RES]
    subprocess.run([CC, *parts, str(o), *LINK, '-lm', '-o', str(exe)], check=True, cwd=ROOT)
    return subprocess.run([str(exe)], capture_output=True, text=True, cwd=ROOT, timeout=180)


def main():
    base = (ROOT / RES).read_text(encoding='utf-8')
    build_base()
    pos = run('positive', base)
    if pos.returncode or '0 项红' not in pos.stdout:
        red_exit('正对照没过', pos)
    print('正对照：t_nvn_res 绿', flush=True)
    print('【负对照开始】', flush=True)
    try:
        for i, (name, edits) in enumerate(MUTANTS):
            code = base
            for old, new in edits:
                if code.count(old) != 1:
                    raise SystemExit('%s：变异锚点不唯一（%d 处）' % (name, code.count(old)))
                code = code.replace(old, new)
            if code.count('if (m->used &&') != 1:
                raise SystemExit(name + '：备忘命中点被改坏')
            r = run('m%d' % i, code)
            out = r.stdout + r.stderr
            if r.returncode == 0:
                raise SystemExit(name + '：变异体居然通过了')
            if '【红】' not in out:
                raise SystemExit(name + '：变异体红了但没出【红】行')
            print('  %s：已拦住' % name, flush=True)
    finally:
        print('【负对照结束】', flush=True)
    print('PASS: 贴图事实签名内容备忘共 %d 个变异体全部被单测拦住' % len(MUTANTS))


main()
