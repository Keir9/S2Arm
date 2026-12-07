#!/usr/bin/env python3
"""图形阶段常量缓冲「GPU 待写回」必须在开通道前解析（rp_draw.c 准备阶段前置，#2100）的点变异：
每个变异体改坏一处，t_nvn_replay 的 t_graphics_cbuf_prep_before_pass 必须红在指定断言上。
每个变异体在 build/ 下的副本里重编 rp_draw.c 再链接，源码树不动。

用法：python3 cbuf_prep_mutation_test.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/cbuf-prep-mutations'
OUT.mkdir(parents=True, exist_ok=True)
CC = os.environ.get('CC', 'cc')
DRAW = 'graphics/nvn/replay/rp_draw.c'

PREP_ELSE = """            if (!pend) continue;   // 没有 GPU 待写回：照旧暂存，不需要镜像
            nvn_gpu_buf mb; uint64_t mo;
            if (rp_buf_resolve(c, ub->addr, len, &mb, &mo)) { g_ub_buf[st][i] = mb; g_ub_off[st][i] = mo; g_ub_ok[st][i] = 1; }"""
PREP_FACTS = """            g_ub_ep[st][i] = g_ub_gen; g_ub_ok[st][i] = 0; g_ub_pq[st][i] = pend ? 2 : 1;
            if (!pend) continue;
            nvn_gpu_buf mb; uint64_t mo;
            if (rp_buf_resolve(c, ub->addr, len, &mb, &mo)) { g_ub_buf[st][i] = mb; g_ub_off[st][i] = mo; g_ub_ok[st][i] = 1; }"""


def no_prep(block):
    return block.replace('if (rp_buf_resolve(', 'if (0 && rp_buf_resolve(', 1)


PREP = [(PREP_ELSE, no_prep(PREP_ELSE)), (PREP_FACTS, no_prep(PREP_FACTS))]
# 图形阶段「只用准备阶段给的镜像、不在通道内现场解析」的限定（#2380 起在 cbuf_mirror 里；带上下一行注释，这行在文件里不唯一）
GUARD = '''    if (st < RP_PROG_STAGES) {
        // Resolving again inside a graphics pass could end it via rp_xfer_cmd.'''
HOLD = '''                    if (!ub->addr || !ub->size) continue;
                    const nvn_gpu_caps *cp = caps_cached();
                    if (cp->max_ubo_range && ub->size > cp->max_ubo_range) continue;
                    if (!rp_buf_gpu_pending(ub->addr, ub->size)) continue;   // 没有 GPU 待写回：照旧暂存，不需要镜像'''

mutations = [
    ('撤掉准备阶段的预解析（回到修前：发绑定时才发现待写回）', PREP,
     'uniform_gpu_pending_unprepared") == 0'),   # 撤掉预解析后：主场景这一笔走「不解析 + 记账」兜底
    ('准备阶段解析不出来时又允许在通道内现场解析（去掉「只许计算阶段」的限定）',
     [*PREP,
      (GUARD, '''    if (0) {
        // Resolving again inside a graphics pass could end it via rp_xfer_cmd.''')],   # 去掉限定：图形阶段没准备也落到 rp_buf_resolve 现场解析
     'uniform_gpu_pending_unprepared") == 1'),   # 去掉限定后：兜底场景会在通道内解析，记账没了
    ('撤掉「全进程零待写回」整段快路',
     [('if (g_ub_none_pending) return CBUF_STAGED;', 'if (0) return CBUF_STAGED;'),
      ('gfx && g_ub_cache_valid && g_ub_none_pending && g_sm_mode != 2', '0'),
      ('!(g_ub_cache_valid && g_ub_none_pending && g_sm_mode != 2)', '(1)')],
     'rp_test_gpu_pending_calls() == 0'),   # 撤掉后：零待写回这一笔仍会逐槽查 pending
    ('撤掉「这一槽预解析已问过、没有待写回」的前置结论',
     [('g_ub_pq[st][entry] == 1) return CBUF_STAGED;', 'g_ub_pq[st][entry] == 9) return CBUF_STAGED;')],
     'rp_test_gpu_pending_calls() == 1'),   # 撤掉后：发绑定 / 屏障又各查一遍
    ('落地后仍用预解析时的镜像（不重查 pending）',
     [('    if (!rp_buf_gpu_pending(ub->addr, len)) return CBUF_STAGED;',
       '    if (0) return CBUF_STAGED;')],
     'g_fb[1][0].u.b.buf == &g_arena_buf'),   # 落地后应回暂存，变异体仍交镜像
    ('拿上一笔的镜像（去掉预解析代际）',
     [('entry >= RP_PROG_ENT_MAX || g_ub_ep[st][entry] != g_ub_gen || !g_ub_ok[st][entry]',
       'entry >= RP_PROG_ENT_MAX || !g_ub_ok[st][entry]')],
     'rp_test_cbuf_mirror(NULL, 0, 0, ub4, 256, 0) == 2'),   # 代际不符应报未准备，变异体交旧镜像
]
others = ['graphics/nvn/tests/t_nvn_replay.c', 'graphics/nvn/tests/nvn_clear_view_unused.c',
          *('graphics/nvn/replay/' + x for x in ('rp_exec.c','rp_split.c', 'rp_copy_t2b.c', 'rp_clear_tex.c', 'rp_draw_tex.c', 'rp_state.c', 'rp_entry.c', 'rp_res.c', 'rp_buf.c', 'rp_pass.c', 'rp_present.c', 'nvn_unimpl.c')),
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
    base = (ROOT / DRAW).read_text(encoding='utf-8')
    pos = run('positive', base)
    if pos.returncode:
        raise SystemExit('正对照没过\n' + pos.stdout[-2000:] + pos.stderr[-1000:])
    print('正对照：', [l for l in pos.stdout.splitlines() if '项检查' in l][-1:], flush=True)
    for i, (name, edits, want) in enumerate(mutations):
        code = base
        for old, new in edits:
            assert code.count(old) == 1, (name, '变异锚点', old[:60])
            code = code.replace(old, new)
        r = run('m%d' % i, code)
        out = r.stdout + r.stderr
        if r.returncode == 0:
            raise SystemExit(name + '：变异体居然通过了')
        if want not in out:
            reds = [l for l in out.splitlines() if '【红】' in l]
            raise SystemExit('%s：红在别处，期望含 %r\n%s' % (name, want, '\n'.join(reds[:6])))
        print('  %s：已拦住（红在「%s」）' % (name, want), flush=True)
    print('PASS: 图形阶段常量缓冲准备前置共 %d 个变异体全部被单测拦住' % len(mutations))


main()
