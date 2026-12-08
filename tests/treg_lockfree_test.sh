#!/usr/bin/env bash
# 门禁只看：graphics/nvn/replay/rp_res.c graphics/nvn/tests/t_treg_lockfree.c
# 贴图登记表无锁读（nvk_treg_lockfree）：单线程开 / 关两档逐字节相同；两线程写读不撕裂、扩容不读到已释放的表；TSan、ASan / UBSan 各一遍；负对照
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"; tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT; cd "$repo"
python3 - "$repo" "$tmp" <<'PY'
import os, re, subprocess, sys
repo, D = sys.argv[1:]; os.chdir(repo); cc = os.environ.get('CC', 'cc')
def die(s): print('【红】' + s); sys.exit(1)
mk = open('runtime/tests/mk/nvn_replay.mk').read()
core = re.search(r'^NVN_REPLAY_CORE := (.*?)\n(?=[^ \t])', mk, re.M | re.S)[1].replace('\\\n', ' ').replace('$(NVN_REPLAY_DIR)', 'graphics/nvn/replay').split()
weak = subprocess.check_output([sys.executable, 'tools/weak_link_decl.py', 'flags', 'replay'], text=True).split() if sys.platform == 'darwin' else []
I = ['-I.', '-Igraphics/nvn/gfx/nvn', '-Igraphics/nvn/gfx/nvn/include', '-Igraphics/nvn/gfx/tex', '-Igraphics/nvn/replay', '-Igraphics/nvn/tests']
F = ['-O1', '-g', '-w', '-DS2A_TEST_TS_ALLOC', '-DS2A_TEST_SEL_MEMO', '-std=c11', '-D_DEFAULT_SOURCE']   # 不开 TREG_SCRUB：走生产里的扩容（旧表留到收局）
def build(srcs, out, san=None):
    subprocess.run([cc, *F, *(['-fsanitize=' + san] if san else []), *I, *srcs, 'graphics/nvn/tests/t_treg_lockfree.c', 'graphics/nvn/tests/nvn_clear_view_unused.c', *weak, '-lm', '-lpthread', '-o', out], check=True)
def run(b, tries=1):
    for _ in range(tries):
        r = subprocess.run([b], capture_output=True, text=True, timeout=300)
        if r.returncode: return False, r.stdout + r.stderr[-400:]
    return True, r.stdout
for san in (None, 'thread', 'address,undefined'):
    b = D + '/t_' + (san or 'plain').replace(',', '_'); build(core, b, san)
    ok, out = run(b)
    if not ok: die('无锁读用例（%s）：%s' % (san or '不带消毒器', out[-500:]))
    print('%s：%s' % (san or '不带消毒器', [l for l in out.splitlines() if '两线程' in l][0]), flush=True)
print('【负对照开始】', flush=True)
src = open('graphics/nvn/replay/rp_res.c').read()
M = [('读方不核序号', '    if (__atomic_load_n(&g_treg_seq, __ATOMIC_RELAXED) != s1) return 0;\n', '', None, 3),
     ('写方登记不推序号', '    treg_w_begin(); treg_put(r, t, v); treg_w_end();', '    treg_put(r, t, v);', None, 3),
     ('扩容立刻放旧表', '                      g_treg_old[g_ntreg_old++] = g_treg; }', '                      free(g_treg); }', 'address', 3),
     ('开关开着也不走无锁读', '    if (g_treg_lf) {\n        if (treg_snap_lockfree', '    if (0) {\n        if (treg_snap_lockfree', None, 1)]
for name, a, b, san, tries in M:
    if src.count(a) != 1: die('负对照锚点失效：' + name)
    open(D + '/rp_res.c', 'w').write(src.replace(a, b))
    build([D + '/rp_res.c' if x.endswith('/rp_res.c') else x for x in core], D + '/m', san)
    ok, _ = run(D + '/m', tries)
    if ok: die('负对照没变红：' + name)
print('负对照 %d 个都红' % len(M)); print('【负对照结束】')
PY
echo 'treg_lockfree_test 全过'
