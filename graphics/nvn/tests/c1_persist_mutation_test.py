#!/usr/bin/env python3
"""程序自带常量段（C1）持久缓冲（rp_draw.c c1_buf_get，Wave P1）的点变异：
每个变异体在 build/ 下的副本里只重编 rp_draw.c 再链接，源码树不动。
  · t_c1_persist：同一程序第二次起复用同一块缓冲（顶点/片元各一块、互不串），换程序不串槽，会话收尾各 release 一次。
  · 负对照：每次重建 / 调用点不分阶段 / 收尾不 release / 建了不挂清单 四种都必须红。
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
DRAW = 'graphics/nvn/replay/rp_draw.c'
CREATES = 'g_buf_creates == b0 + run[i].creates'
STAGES = 'g_fb[0][0].u.b.buf != g_fb[1][0].u.b.buf'
CONTENT = '!memcmp(g_fb[1][0].u.b.buf->cpu, run[i].want, run[i].len)'
RELEASES = 'g_buf_releases == r0 + 3'

HOT = '    if (e && e->buf[st] && e->len[st] == n) { *sl = (nvn_gpu_slice){e->buf[st], 0, NULL, 0}; return 1; }'
LOCK = '    if (e && e->buf[st] && e->len[st] == n) {\n        nvn_gpu_buf b = e->buf[st];'
CALL = 'if (!c1_buf_get(pg, pi, &sl))'
FREE = '          for (int st = 0; st < RP_PROG_STAGES; st++) if (e->buf[st]) nvn_gpu_buf_release(e->buf[st], NULL, NULL);'
LINK = '    ne->next = g_c1_all; g_c1_all = ne;'

mutations = [
    ('每次重建', [(HOT, '    if (0) { *sl = (nvn_gpu_slice){e->buf[st], 0, NULL, 0}; return 1; }   // 变异：不走 memo'),
                  (LOCK, '    if (0) {\n        nvn_gpu_buf b = e->buf[st];')], CREATES),
    ('调用点不分阶段（都取第 0 片）', [(CALL, 'if (!c1_buf_get(pg, 0, &sl))   // 变异：所有阶段共用第 0 片')], (CONTENT, STAGES, 'g_fb[1][0].u.b.buf &&')),
    ('收尾不 release', [(FREE, '          /* 变异：会话收尾不 release */')], RELEASES),
    ('建了不挂清单（收尾漏放）', [(LINK, '    /* 变异：不挂清单 */')], RELEASES),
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
