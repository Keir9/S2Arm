#!/bin/sh
# S2Arm Linux job environment.  The launcher runs every job through this file:
#   . "$S2A_UI_RUNTIME/s2arm_env.sh" && cd "$S2A_UI_ENGINE" && python3 ...
# Paths are derived from this file, never from the caller's current directory.
set -eu
if [ -n "${S2A_UI_RUNTIME:-}" ]; then
    R=$(CDPATH= cd -- "$S2A_UI_RUNTIME/.." && pwd)
else
    R=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
fi
export S2A_ENGINE="$R/Engine"
export S2A_RUNTIME="$R/Runtime"
# 同 macOS 适配层：不读用户 site-packages，也不用手动 PYTHONHOME（随包 Python 自己知道 prefix；设错反而起不来）。
unset PYTHONPATH PYTHONHOME 2>/dev/null || true
export PYTHONNOUSERSITE=1
export S2A_FONTS="$R/Fonts"
export S2A_BASH=/bin/bash
export S2A_METAL_SHIM="$S2A_ENGINE/tools/darling-metal"
# Darling 安装前缀（与 Darling 自己的布局一致：bin/darling + libexec/darling 基础系统）。
# AppImage 里用 proot 把它绑到一个固定路径，前缀里的 overlay 才不会因每次挂载点不同而失效。
export S2A_DARLING_INSTALL="${S2A_DARLING_INSTALL:-$R/darling}"
export S2A_DARLING_GUEST="${S2A_DARLING_GUEST:-/opt/s2arm-darling}"
export S2A_DARLING_ROOT="${S2A_DARLING_ROOT:-$S2A_DARLING_INSTALL/libexec/darling}"
export S2A_DARLING_PREFIX="${S2A_DARLING_PREFIX:-$HOME/.local/share/S2Arm/darling-prefix}"
if [ -x "$R/darling/proot" ]; then
    export S2A_DARLING_PROOT="$R/darling/proot"
    export S2A_DARLING_BIND="$R/darling:$S2A_DARLING_GUEST"
fi
export S2A_METAL_TOOLCHAIN="${S2A_METAL_TOOLCHAIN:-$HOME/.local/share/S2Arm/metal/toolchain}"
export PATH="$S2A_RUNTIME/python/bin:$S2A_RUNTIME/tools:$S2A_RUNTIME/zstd:$S2A_METAL_SHIM:$PATH"
export PYTHONUTF8=1
export PYTHONDONTWRITEBYTECODE=1
export LC_ALL=C.UTF-8
export S2A_METAL_BACKEND="${S2A_METAL_BACKEND:-darling}"
