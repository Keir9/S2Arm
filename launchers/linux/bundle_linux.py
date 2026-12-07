#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Assemble a Linux launcher directory (and optionally an AppImage).

  python3 launchers/linux/bundle_linux.py <目标> \
      --launcher <dotnet publish 输出目录> \
      --runtime <Runtime 目录> \
      --shell <预编壳目录> \
      --fonts <7 份 .bfttf 目录> \
      --prepare <Binaries/Prepare 目录> \
      --darling <Darling standalone 安装前缀（bin/darling-run + libexec/darling + 可选 proot）> \
      [--tzdata <output 目录>] [--appimage <输出.AppImage>]

The target must not exist.  ``--launcher`` contains S2Arm plus Avalonia's
native libraries; ``--shell`` is the same prebuilt iOS shell used by the Mac
and Windows launchers.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "launchers/macos"))
sys.path.insert(0, str(ROOT / "launchers/windows"))


def say(message: str) -> None:
    print(message, flush=True)


def copy_tree(source: Path, target: Path) -> None:
    if target.exists():
        shutil.rmtree(target)
    shutil.copytree(source, target, symlinks=True)


def copy_into(source: Path, target: Path, skip: tuple[str, ...] = ()) -> None:
    target.mkdir(parents=True, exist_ok=True)
    for item in source.iterdir():
        if item.suffix in skip:
            continue
        destination = target / item.name
        if destination.exists():
            shutil.rmtree(destination) if destination.is_dir() else destination.unlink()
        shutil.copytree(item, destination, symlinks=True) if item.is_dir() else shutil.copy2(item, destination)


def shell_id(shell: Path) -> str:
    return json.loads((shell / "manifest.json").read_text(encoding="utf-8"))["details"]["shellId"]


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("target", type=Path)
    parser.add_argument("--launcher", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--shell", type=Path, required=True)
    parser.add_argument("--fonts", type=Path, required=True)
    parser.add_argument("--prepare", type=Path, required=True)
    parser.add_argument("--darling", type=Path, required=True)
    parser.add_argument("--tzdata", type=Path)
    parser.add_argument("--ipsw", type=Path, help="ipsw 二进制（一键下载 Apple 工具链用）")
    parser.add_argument("--sevenzip", type=Path, help="7z / 7zz 二进制")
    parser.add_argument("--impactor", type=Path, help="ThirdParty/Impactor 目录（Impactor Linux AppImage + plumesign-linux）")
    parser.add_argument("--appimage", type=Path)
    args = parser.parse_args(argv)
    target = args.target.resolve()
    if target.exists():
        raise SystemExit(f"error: {target} already exists")
    target.mkdir(parents=True)

    say("[bundle] 启动器")
    copy_into(args.launcher.resolve(), target, skip=(".dbg", ".pdb"))
    for shared in target.glob("*.so"):
        shared.chmod(shared.stat().st_mode | 0o111)
    for name in ("S2Arm",):
        if not (target / name).is_file():
            raise SystemExit(f"error: {target} has no {name} (dotnet publish output)")

    say("[bundle] Engine 快照")
    from bundle_engine import snapshot_files
    engine = target / "Engine"
    engine.mkdir()
    for relative in snapshot_files(ROOT):
        src = ROOT / relative
        if src.is_file():
            destination = engine / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, destination)
    copy_tree(args.prepare.resolve(), engine / "Binaries/Prepare")
    if args.tzdata:
        copy_tree(args.tzdata.resolve(), engine / "Binaries/Prepare/Tzdata/output")

    say("[bundle] Runtime / Shell / Fonts")
    copy_tree(args.runtime.resolve(), target / "Runtime")
    copy_tree(args.shell.resolve(), target / "Shell")
    copy_tree(args.fonts.resolve(), target / "Fonts")
    if args.impactor:
        copy_tree(args.impactor.resolve(), target / "ThirdParty/Impactor")
    if args.ipsw or args.sevenzip:
        tools = target / "Runtime/tools"
        tools.mkdir(parents=True, exist_ok=True)
        for source, name in ((args.ipsw, "ipsw"), (args.sevenzip, "7z")):
            if source:
                shutil.copy2(source.resolve(), tools / name)
                (tools / name).chmod(0o755)

    say("[bundle] Darling")
    darling = target / "darling"
    darling.mkdir()
    source_root = args.darling / "root"
    if not source_root.is_dir():
        source_root = args.darling / "libexec/darling"
    for item in args.darling.iterdir():
        if item in (args.darling / "root", args.darling / "libexec"):
            continue
        destination = darling / item.name
        shutil.copytree(item, destination, symlinks=True) if item.is_dir() else shutil.copy2(item, destination)
    if source_root.is_dir():
        # Darling 自己的布局：<安装前缀>/libexec/darling 是基础系统。
        destination = darling / "libexec/darling"
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(source_root, destination, symlinks=True)
    else:
        raise SystemExit(f"error: {args.darling} has no root/ or libexec/darling")
    if not (darling / "bin/darling-run").is_file():
        raise SystemExit(f"error: {args.darling} has no bin/darling-run (Darling standalone launcher)")
    if not (darling / "proot").is_file():
        say("[bundle] 🟡 没有 proot：AppImage 每次挂载点不同会让 Darling 前缀失效，建议随包带 proot")
    # The guest home may hold ~/.cache/clang/ModuleCache from a build-machine test run; never ship it.
    guest_home = darling / "libexec/darling/home"
    if guest_home.is_dir():
        for cache in list(guest_home.glob("*/.cache")) + list(guest_home.glob(".cache")):
            shutil.rmtree(cache, ignore_errors=True)
            say(f"[bundle] 清掉构建机的 Darling 缓存：{cache.relative_to(darling)}")
        for entry in guest_home.iterdir():
            if entry.is_dir():
                shutil.rmtree(entry, ignore_errors=True)
            else:
                entry.unlink(missing_ok=True)
        guest_home.chmod(0o755)
    # Container-mode `darling` is setuid; AppImages mount nosuid and S2Arm only uses darling-run.
    setuid = darling / "bin/darling"
    if setuid.exists():
        setuid.unlink()

    sid = shell_id(args.shell)
    (engine / "engine.json").write_text(json.dumps({"schema": 1, "source": "linux", "shellId": sid}, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    apprun = target / "AppRun"
    apprun.write_text('#!/bin/sh\nHERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\nexport S2A_APPIMAGE_DIR="$HERE"\nexport S2A_UI_RUNTIME="$HERE/Runtime"\n. "$HERE/Runtime/s2arm_env.sh"\nexec "$HERE/S2Arm" "$@"\n', encoding="utf-8")
    apprun.chmod(0o755)

    if args.appimage:
        _appimage(target, args.appimage)
    say(f"[bundle] 🟢 {target}")
    return 0


def _appimage(target: Path, output: Path) -> None:
    tool = shutil.which("appimagetool") or shutil.which("appimagetool-x86_64.AppImage")
    if not tool:
        say("[bundle] 🟡 没有 appimagetool：只生成了目录，可用 appimagetool 再打包")
        return
    desktop = target / "S2Arm.desktop"
    desktop.write_text("[Desktop Entry]\nType=Application\nName=S2Arm\nExec=S2Arm\nIcon=S2Arm\nCategories=Utility;\n", encoding="utf-8")
    icon = target / "S2Arm.png"
    source = ROOT / "launchers/macos/Branding/AppIcon-1024.png"
    if source.is_file():
        shutil.copy2(source, icon)
    env = dict(os.environ, ARCH="x86_64")
    subprocess.run([tool, str(target), str(output)], check=True, env=env)


if __name__ == "__main__":
    raise SystemExit(main())
