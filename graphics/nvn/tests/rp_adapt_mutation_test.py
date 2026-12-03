#!/usr/bin/env python3
"""自适应中途交段（sub_split adapt 分支）点变异负对照：t_rp_adapt 按 argv 模式跑（nocut/cut/drawgate），
base 段数模式必须为 4/5/4；撤墙钟门限 → nocut 也切（nocut==cut）；撤笔数门 → drawgate 也切（drawgate==cut）。
源码树不动：变异体复制到 build/ 下重编。用法：python3 graphics/nvn/tests/rp_adapt_mutation_test.py"""
import pathlib
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[3]
CORE = ['graphics/nvn/replay/' + x for x in (
    'rp_copy_t2b.c', 'rp_clear_tex.c', 'rp_draw_tex.c', 'rp_state.c', 'rp_entry.c', 'rp_res.c', 'rp_buf.c',
    'rp_pass.c', 'rp_present.c', 'rp_draw.c', 'rp_split.c', 'nvn_unimpl.c')]
CORE += ['graphics/nvn/gfx/nvn/nvn_tex.c', 'graphics/nvn/gfx/tex/nvn_deswizzle.c']
TEST = ['graphics/nvn/tests/t_rp_adapt.c', 'graphics/nvn/tests/nvn_clear_view_unused.c']
FLAGS = ['-O1', '-g', '-std=c11', '-D_DEFAULT_SOURCE', '-DS2A_RP_ADAPT_TEST', '-DS2A_TEST_TS_ALLOC', '-DS2A_GPU_LAND_TEST', '-DS2A_TEST_TREG_SCRUB',
         '-Wall', '-Wextra', '-Wno-unused-parameter',
         '-I.', '-Igraphics/nvn/gfx/nvn', '-Igraphics/nvn/gfx/nvn/include', '-Igraphics/nvn/gfx/tex', '-Igraphics/nvn/replay']
MODES = ('nocut', 'cut', 'drawgate', 'latgate')

MUTANTS = [
    ('撤掉墙钟门限（大门限档也切段）', 'if (now_ns() - g_cut_wall < (uint64_t)adapt_ms * 1000000ull) return;', 'if (0) return;',
     lambda s: s['nocut'] == s['cut'], 'RED M1-wallgate：撤墙钟门限后 nocut 应等于 cut'),
    ('撤掉笔数下限门（几笔慢绘制也切）', 'if (nd - g_cut_draws < ymin) return;', 'if (0) return;',
     lambda s: s['drawgate'] == s['cut'], 'RED M2-drawgate：撤笔数门后 drawgate 应等于 cut'),
    ('撤掉积压门（GPU 没积压也切）', 'if (lmin > 0 && __atomic_load_n(&g_seg_lat_ewma, __ATOMIC_RELAXED) < lmin * 1000000ull) return;', 'if (0) return;',
     lambda s: s['latgate'] == s['cut'], 'RED M3-latgate：撤积压门后 latgate 应等于 cut'),
]


def build(exec_obj, out):
    cmd = ['cc', *FLAGS, '-w', '-o', str(out), *TEST, str(exec_obj), *CORE, '-lm']
    return subprocess.run(cmd, cwd=REPO, capture_output=True, text=True)


def segs(binpath):
    r = {}
    for m in MODES:
        p = subprocess.run([str(binpath), m], capture_output=True, text=True, cwd=REPO)
        line = [l for l in p.stdout.splitlines() if l.startswith('SEGS')]
        if p.returncode not in (0, 1) or not line:
            return None
        r[m] = int(line[0].split()[-1])
    return r


def main() -> int:
    fails = []
    with tempfile.TemporaryDirectory(prefix='rp_adapt_mut_') as td:
        work = pathlib.Path(td)
        base_o = work / 'rp_exec_base.o'
        r = subprocess.run(['cc', *FLAGS, '-DS2A_RP_EXEC_TEST_CLOCK', '-Werror', '-c', str(REPO / 'graphics/nvn/replay/rp_exec.c'), '-o', str(base_o)], cwd=REPO, capture_output=True, text=True)
        if r.returncode:
            print('RED 本体 rp_exec 编译失败', r.stderr[-400:])
            return 1
        bin_base = work / 't_base'
        if build(base_o, bin_base).returncode:
            print('RED 本体链接失败')
            return 1
        base = segs(bin_base)
        if base != {'nocut': 4, 'cut': 5, 'drawgate': 4, 'latgate': 4}:
            print('RED 本体段数模式不是 4/5/4/4：', base)
            return 1
        print('本体全绿：段数模式', base)
        print('【负对照开始】')

        for i, (why, old, new, pred, redline) in enumerate(MUTANTS):
            text = (REPO / 'graphics/nvn/replay/rp_exec.c').read_text(encoding='utf-8')
            if text.count(old) != 1:
                fails.append(f'{why}：锚点不唯一或缺失')
                continue
            mc = work / f'rp_exec_mut{i}.c'
            mc.write_text(text.replace(old, new), encoding='utf-8')
            mo = work / f'rp_exec_mut{i}.o'
            r = subprocess.run(['cc', *FLAGS, '-DS2A_RP_EXEC_TEST_CLOCK', '-w', '-c', str(mc), '-o', str(mo)], cwd=REPO, capture_output=True, text=True)
            if r.returncode:
                fails.append(f'{why}：变异体编译失败（编译失败不算有效的红）')
                continue
            bin_mut = work / f't_mut{i}'
            if build(mo, bin_mut).returncode:
                fails.append(f'{why}：变异体链接失败')
                continue
            s = segs(bin_mut)
            if s is None:
                fails.append(f'{why}：变异体运行失败')
            elif not pred(s):
                fails.append(f'{why}：段数模式 {s} 未体现变异效果')
            else:
                print(f'变异{i} 行为偏移如预期 {s}（{why}）→ {redline}')
    if fails:
        for f in fails:
            print('RED', f)
        return 1
    print('【负对照结束】')
    print(f'rp_adapt_mutation：{len(MUTANTS)} 个变异体全部被段数模式判红')
    return 0


if __name__ == '__main__':
    sys.exit(main())
