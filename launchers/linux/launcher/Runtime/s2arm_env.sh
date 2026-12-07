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
if [ -n "${S2A_UI_ENGINE:-}" ]; then
    export S2A_ENGINE="$(CDPATH= cd -- "$S2A_UI_ENGINE" && pwd)"
else
    export S2A_ENGINE="$R/Engine"
fi
export S2A_RUNTIME="$R/Runtime"
# 同 macOS 适配层：不读用户 site-packages，也不用手动 PYTHONHOME（随包 Python 自己知道 prefix；设错反而起不来）。
unset PYTHONPATH PYTHONHOME 2>/dev/null || true
export PYTHONNOUSERSITE=1
export S2A_FONTS="$R/Fonts"
export S2A_BASH=/bin/bash
export S2A_METAL_SHIM="$S2A_ENGINE/tools/darling-metal"
# Darling 安装前缀（bin/darling-run + bin/darlingserver + libexec/darling 基础系统）。
# 随包目录有就用随包的；开发机 / 系统安装（Arch 的 darling-bin 等）回落到 /usr。
if [ -x "$R/darling/bin/darling-run" ]; then
    export S2A_DARLING_INSTALL="${S2A_DARLING_INSTALL:-$R/darling}"
elif [ -x /usr/bin/darling-run ]; then
    export S2A_DARLING_INSTALL="${S2A_DARLING_INSTALL:-/usr}"
elif [ -x "$HOME/.local/share/S2Arm/darling/bin/darling-run" ]; then
    export S2A_DARLING_INSTALL="${S2A_DARLING_INSTALL:-$HOME/.local/share/S2Arm/darling}"
else
    export S2A_DARLING_INSTALL="${S2A_DARLING_INSTALL:-$R/darling}"
fi
export S2A_DARLING_ROOT="${S2A_DARLING_ROOT:-$S2A_DARLING_INSTALL/libexec/darling}"
if [ "$S2A_DARLING_INSTALL" = "$R/darling" ] && [ -x "$R/darling/proot" ]; then
    # AppImage 的挂载点每次都不同，而 darling-run 的安装前缀编死在二进制里：
    # 用 proot 把随包目录绑到固定路径，darlingserver 才能找到 mldr 和基础系统。
    export S2A_DARLING_PROOT="$R/darling/proot"
    export S2A_DARLING_GUEST="${S2A_DARLING_GUEST:-/opt/s2arm-darling}"
    export S2A_DARLING_BIND="$R/darling:$S2A_DARLING_GUEST"
fi
export S2A_METAL_TOOLCHAIN="${S2A_METAL_TOOLCHAIN:-$HOME/.local/share/S2Arm/metal/toolchain}"
# 预编件里的 spirv-cross 命令行（dmsh_chain 按 PATH 上的 spirv-cross 核版本锁）。
PREBUILT_TOOLS="${S2A_PREBUILT_TOOLS:-$S2A_ENGINE/Binaries/Prepare}"
if [ -d "$PREBUILT_TOOLS/spvc/cli/bin" ]; then
    export PATH="$PREBUILT_TOOLS/spvc/cli/bin:$PATH"
fi
export PATH="$S2A_RUNTIME/python/bin:$S2A_RUNTIME/tools:$S2A_RUNTIME/zstd:$S2A_METAL_SHIM:$PATH"
export PYTHONUTF8=1
export PYTHONDONTWRITEBYTECODE=1
export LC_ALL=C.UTF-8
export S2A_METAL_BACKEND="${S2A_METAL_BACKEND:-darling}"
