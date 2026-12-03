#!/usr/bin/env python3
"""t_rp_par 的变异负对照。源码树不动：变异体复制到 build/ 下重编（-I 变异目录优先）。
真正的 TLS 化负对照是修前代码本身：共享 rp_S 时本测试红在 R1-crosstalk（X 见 Y 的绑定 88002），
该红行记在 PR 正文；这里的变异体守卫判据观察点。
用法：python3 graphics/nvn/tests/rp_par_mutation_test.py"""
import pathlib
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[3]
CORE = ['graphics/nvn/replay/' + x for x in (
    'rp_exec.c', 'rp_copy_t2b.c', 'rp_clear_tex.c', 'rp_draw_tex.c', 'rp_state.c', 'rp_entry.c', 'rp_res.c', 'rp_buf.c',
    'rp_pass.c', 'rp_present.c', 'rp_draw.c', 'rp_split.c', 'nvn_unimpl.c')]
CORE += ['graphics/nvn/gfx/nvn/nvn_tex.c', 'graphics/nvn/gfx/tex/nvn_deswizzle.c']
TEST = ['graphics/nvn/tests/t_rp_par.c', 'graphics/nvn/tests/nvn_clear_view_unused.c']
FLAGS = ['-O1', '-g', '-std=c11', '-D_DEFAULT_SOURCE', '-DS2A_TEST_TS_ALLOC', '-DS2A_GPU_LAND_TEST', '-DS2A_TEST_TREG_SCRUB', '-DS2A_RP_PAR_TEST',
         '-Wall', '-Wextra', '-Wno-unused-parameter',
         '-I.', '-Igraphics/nvn/gfx/nvn', '-Igraphics/nvn/gfx/nvn/include', '-Igraphics/nvn/gfx/tex', '-Igraphics/nvn/replay']

MUTANTS = [
    ('串扰判据读错槽（hook 观察点守卫）',
     [('graphics/nvn/replay/rp_draw.c', 'rp_par_last_draw_tex = rp_S.tex[1][5];', 'rp_par_last_draw_tex = rp_S.tex[0][5];')],
     'RED R1-crosstalk'),
]


def build(overrides, out):
    srcs = [str(overrides.get(p, REPO / p)) for p in CORE]
    cmd = ['cc', *FLAGS, '-w', '-o', str(out), *TEST, *srcs, '-lm', '-lpthread']
    return subprocess.run(cmd, cwd=REPO, capture_output=True, text=True)


def main() -> int:
    fails = []
    with tempfile.TemporaryDirectory(prefix='rp_par_mut_') as td:
        work = pathlib.Path(td)
        bin_base = work / 't_base'
        r = build({}, bin_base)
        if r.returncode:
            print('RED 本体编译失败', r.stderr[-600:])
            return 1
        r = subprocess.run([str(bin_base)], capture_output=True, text=True, cwd=REPO)
        if r.returncode or '0 项红' not in r.stdout:
            print('RED 本体未全绿：', r.stdout.strip()[-200:])
            return 1
        print('本体全绿：', [l for l in r.stdout.splitlines() if '项检查' in l][-1])
        print('【负对照开始】')
        for i, (why, edits, expect) in enumerate(MUTANTS):
            overrides = {}
            ok = True
            for rel, old, new in edits:
                target = REPO / rel
                text = target.read_text(encoding='utf-8')
                if text.count(old) != 1:
                    fails.append(f'{why}：锚点不唯一或缺失 {rel}')
                    ok = False
                    break
                mut = work / (pathlib.Path(rel).stem + '_mut' + pathlib.Path(rel).suffix)
                mut.write_text(text.replace(old, new), encoding='utf-8')
                overrides[rel] = mut
            if not ok:
                continue
            bin_mut = work / f't_mut{i}'
            r = build(overrides, bin_mut)
            if r.returncode:
                fails.append(f'{why}：变异体编译失败（编译失败不算有效的红）')
                continue
            r = subprocess.run([str(bin_mut)], capture_output=True, text=True, cwd=REPO)
            if r.returncode == 0 or expect not in r.stdout:
                fails.append(f'{why}：期望 {expect}，实得退出 {r.returncode} / 输出 {r.stdout.strip()[-160:]}')
            else:
                print(f'变异{i} 红在 {expect}（{why}）')
    if fails:
        for f in fails:
            print('RED', f)
        return 1
    print('【负对照结束】')
    print(f'rp_par_mutation：{len(MUTANTS)} 个变异体全部红在指定断言')
    return 0


if __name__ == '__main__':
    sys.exit(main())
