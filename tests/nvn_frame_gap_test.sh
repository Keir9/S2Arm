#!/usr/bin/env bash
# 门禁只看：graphics/nvn/replay/rp_frame_gap.h graphics/nvn/tests/t_frame_gap.c graphics/nvn/replay/rp_exec.c android/native/nvn/backend_vulkan.c
# 帧内段间空：单测 + 接线 + 负对照。报给游戏的整条路径另在 t_nvn_replay t_frame_gap_report。
set -euo pipefail
repo="$(cd "$(dirname "$0")/.." && pwd)"; tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
C=("${CC:-cc}" -std=gnu11 -O1 -Wall -Wextra -Werror -I "$tmp" -I "$repo/graphics/nvn/replay")
"${C[@]}" -o "$tmp/t" "$repo/graphics/nvn/tests/t_frame_gap.c"; "$tmp/t"
python3 - "$repo" <<'PY'
import sys
r = sys.argv[1]; need = {'graphics/nvn/replay/rp_exec.c': ['gap_done(p->frame, d)', 'gap_done(m->frame, d)', 'gap_done(s->frame, d)', 'rp_gap_report_tick(t, gap_ns, s2a_guest_tick_hz())', 'gap_ns && timestamp', 'rp_gap_report_tick(t, act, s2a_guest_tick_hz())', 'i < ts_last_i', 'd->status == NVN_GPU_DONE_OK && d->time_kind == NVN_GPU_TIME_DEVICE'],
     }   # 本仓（S2Arm）只核回放核心侧：安卓后端不出设备钟段时（NVN_GPU_TIME_DEVICE），帧内段间空在安卓上不生效；鸿蒙后端那几处接线在 S2Harmony 核
bad = [f'{f}: {x}' for f, xs in need.items() for x in xs if x not in open(f'{r}/{f}', encoding='utf-8').read()]
if bad: print('【红】接线没了：' + '、'.join(bad)); sys.exit(1)
print('接线 %d 处都在' % sum(len(v) for v in need.values()))
PY
echo "【负对照开始】"
neg() { rm -f "$tmp/rp_frame_gap.h"; python3 - "$repo/graphics/nvn/replay/rp_frame_gap.h" "$tmp/rp_frame_gap.h" "$2" "$3" <<'PY'
import sys
s = open(sys.argv[1], encoding='utf-8').read(); assert s.count(sys.argv[3]) == 1, '负对照锚点失效：' + sys.argv[3]
open(sys.argv[2], 'w', encoding='utf-8').write(s.replace(sys.argv[3], sys.argv[4], 1))
PY
  "${C[@]}" -Wno-unused-parameter -Wno-unused-variable -o "$tmp/n" "$repo/graphics/nvn/tests/t_frame_gap.c"; set +e; "$tmp/n" > "$tmp/o" 2>&1; rc=$?; set -e
  if [ "$rc" -eq 0 ] || ! grep -q "【红】$4" "$tmp/o"; then cat "$tmp/o"; echo "【红】负对照（$1）没有让 $4 变红"; exit 1; fi
  echo "负对照（$1）红（预期）：$(grep "【红】$4" "$tmp/o" | head -1)"; }
neg "不扣" 'return d < tick ? tick - d : tick;' 'return tick;' '①'
neg "跨度全扣（把活也扣掉）" 'return span > s->sum ? span - s->sum : 0;' 'return span;' '①'
neg "换帧不清槽" '    if (!s->used || s->f != f) { s->t1' '    if (!s->used) { s->t1' '③'
neg "没有时刻的段也算" 'if (!t1 || t1 < t0) return;' ';' '②'
neg "段间空也算活" 'if (hi > lo) t += hi - lo;' 't = b - a;' '⑤'
neg "不裁到区间里" 's->v[i][0] > a ? s->v[i][0] : a' 's->v[i][0]' '⑤'
neg "首段头之前也给" 'a < s->t0 || ' '' '⑥'
neg "超过末段尾也给" 'b > s->t1 || ' '' '⑥'
neg "段重叠也给" 's->sum > s->t1 - s->t0 || ' '' '⑥'
neg "记不全也给" 's->n > RP_GAP_SEGS || ' '' '⑥'
echo "【负对照结束】"; echo "nvn_frame_gap_test 全过（单测 + 接线 + 10 个负对照）"
