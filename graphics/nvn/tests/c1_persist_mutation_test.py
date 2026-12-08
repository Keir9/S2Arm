#!/usr/bin/env python3
# 【负对照开始】下面的变异体按设计跑红；反证输出到【负对照结束】为止
# 【负对照结束】
"""程序自带常量段（C1）持久缓冲（rp_draw.c c1_buf_get，Wave P1）的点变异：
每个变异体在 build/ 下的副本里只重编 rp_draw.c 再链接，源码树不动。
  · t_c1_persist：同一程序第二次起复用同一块缓冲（顶点/片元各一块、互不串），换程序不串槽，会话收尾各 release 一次。
  · 负对照：重复插表 / 失败不回退 / 硬帽失效 / 跨 slab 阶段共用第 0 块，四种都必须红；1,024 程序 × 5 轮只建一块 slab。
用法：python3 c1_persist_mutation_test.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from mut_red import red_exit   # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/c1-persist-mutations'
OUT.mkdir(parents=True, exist_ok=True)
CC = os.environ.get('CC', 'cc')
SRC = 'graphics/nvn/replay/rp_draw.c'

FIND = '        if (e->pg == pg) return e;'
FALLBACK = '    return slc_get_x(c, (uint64_t)(uintptr_t)pg ^ (uint64_t)(st + 1) << 60, n, pg->c1[st], sl, 1);'
CAP = '    if (g_c1_nslab >= c1_slab_cap()) return 0;'
ENTRIES = 'rp_test_c1_entries() == NP'
DRAW = 'g_gdraws == 1 && g_fb[1][0].u.b.buf == &g_arena_buf'

mutations = [
    ('同一程序每次访问都重复插表', [(FIND, '        if (0) return e;   // 变异：不认已有条目')], ENTRIES),
    ('建不出来也不回退', [(FALLBACK, '    return 0;   // 变异：不回退 slc_get_x')], DRAW),
    ('硬帽失效（满了还建）', [(CAP, '    /* 变异：不判硬帽 */')], DRAW),
    ('跨 slab 阶段共用第 0 块', [('            e->slab[k] = kb; e->off[k] = ko; e->len[k] = nk;',
                                  '            e->slab[k] = e->slab[0] ? e->slab[0] : kb; e->off[k] = ko; e->len[k] = nk;   // 变异：阶段共用第 0 块')],
     's0.buf && s1.buf && s0.buf != s1.buf'),
    ('前置 1 格缓存被撤掉', [('    if (pg == g_c1_last_pg && g_c1_last_buf[st] && g_c1_last_len[st] == n) {',
                              '    if (0 && pg == g_c1_last_pg && g_c1_last_buf[st] && g_c1_last_len[st] == n) {')],
     'rp_test_c1_cache_hits() == h0 + 1'),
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
    src = (ROOT / SRC).read_text(encoding='utf-8')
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
    print('PASS: C1 持久缓冲共 %d 个变异体全部被单测拦住' % len(mutations))


main()
