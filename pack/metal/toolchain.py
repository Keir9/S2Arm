# SPDX-License-Identifier: Apache-2.0
"""Fetch and unpack Apple's minimal Metal shader toolchain on Linux.

The Apple binaries themselves are not redistributed by S2Arm.  This module
downloads the pinned Apple MobileAsset, verifies its SHA-256, decrypts it with
`ipsw`, and extracts only the files a shader build needs:

  bin/metal
  bin/air-lld  (bin/metallib is a symlink)
  lib/clang/<version>/include/...
  lib/clang/<version>/lib/darwin/libmetal_rt_osx.a

It is used by the Linux launcher's one-click "offline shaders" setup.  The
Metal tools are then executed through Darling (tools/darling-metal/xcrun), not
through Wine.
"""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

# Build 17B54 (Metal 32023.830), the minimal asset used by mini-metal-toolchain.
# Apple posts newer builds; S2Arm pins one so a release is reproducible.  The
# downloader is deliberately separate from Apple's own installer and requires
# the user to accept Apple's terms first.
VERSION = "17B54"
URL = ("https://updates.cdn-apple.com/2025/mobileassets/022-20354/"
       "192ADD28-31EE-43C8-972D-E5BED5FB1845/com_apple_MobileAsset_MetalToolchain/"
       "637B0E26-E00A-488B-BA3B-CB50A8ECFD74.aar")
SHA256 = "84f1cec3984878294777349e794f7bff0407e501a728bd600dc8605fa36abf6f"
KEY = "v7VbaT39JmQPp5p4N3HoVPAKcZ5vyhY+nnjMRD79z5E="


class ToolchainError(RuntimeError):
    pass


def default_root() -> Path:
    value = os.environ.get("S2A_METAL_TOOLCHAIN")
    return Path(value) if value else Path.home() / ".local/share/S2Arm/metal/toolchain"


def available(root: Path | None = None) -> bool:
    root = Path(root or default_root())
    return (root / "bin/metal").is_file() and (root / "bin/air-lld").is_file()


def _run(command: list[str], **kwargs) -> subprocess.CompletedProcess:
    result = subprocess.run(command, capture_output=True, text=True, **kwargs)
    if result.returncode:
        tail = (result.stdout + result.stderr).strip().splitlines()[-4:]
        raise ToolchainError(f"{Path(command[0]).name} exited {result.returncode}: " + " / ".join(tail))
    return result


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _download(url: str, destination: Path, sha256: str, progress=None) -> None:
    request = urllib.request.Request(url, headers={"User-Agent": "S2Arm-Linux-Metal/1"})
    with urllib.request.urlopen(request, timeout=60) as response, destination.open("wb") as output:
        total = int(response.headers.get("Content-Length") or 0)
        done = 0
        while True:
            chunk = response.read(1 << 20)
            if not chunk:
                break
            output.write(chunk)
            done += len(chunk)
            if progress:
                progress(done, total)
    got = _sha256(destination)
    if got != sha256:
        destination.unlink(missing_ok=True)
        raise ToolchainError(f"downloaded asset SHA-256 is {got}, expected {sha256}")


def _find_one(root: Path, pattern: str) -> Path:
    matches = sorted(root.glob(pattern))
    if not matches:
        raise ToolchainError(f"toolchain asset has no {pattern}")
    return matches[0]


def _extract_minimal(dmg: Path, work: Path) -> tuple[Path, Path]:
    """Extract the Metal files from the cryptex DMG; return (metal, resource dir)."""
    seven = os.environ.get("S2A_7Z") or shutil.which("7z") or shutil.which("7zz")
    if not seven:
        raise ToolchainError("7z is required to unpack Apple's MetalToolchain DMG")
    out = work / "xctoolchain"
    patterns = [
        "Metal.xctoolchain/usr/metal/current",
        "Metal.xctoolchain/usr/metal/*/bin/metal",
        "Metal.xctoolchain/usr/metal/*/bin/air-lld",
        # All clang resources: headers and every libmetal_rt_*/libair_rt_* for ios/osx/tvos/...
        # (extracting only libmetal_rt_osx.a makes `metal -target air64-apple-ios...` fail to open
        #  libmetal_rt_ios.a).
        "Metal.xctoolchain/usr/metal/*/lib/clang/*",
        "Metal.xctoolchain/ToolchainInfo.plist",
    ]
    _run([seven, "x", "-y", f"-o{out}", str(dmg), *patterns])
    metal = _find_one(out, "Metal.xctoolchain/usr/metal/*/bin/metal")
    resource = metal.parent.parent / "lib/clang"
    return metal, resource


def install_from_directory(source: Path, root: Path | None = None) -> Path:
    """Normalize an existing Metal.xctoolchain / toolchain directory."""
    source = Path(source)
    root = Path(root or default_root())
    if (source / "bin/metal").is_file():
        metal, air, resource = source / "bin/metal", source / "bin/air-lld", source / "lib/clang"
    else:
        metal, resource = _extract_layout(source)
        air = metal.parent / "air-lld"
    if not metal.is_file() or not air.is_file():
        raise ToolchainError(f"{source} is not a Metal toolchain (metal / air-lld missing)")
    _install(metal, air, resource, root)
    return root


def _extract_layout(xctoolchain: Path) -> tuple[Path, Path]:
    metal = _find_one(xctoolchain, "usr/metal/*/bin/metal")
    return metal, metal.parent.parent / "lib/clang"


def _install(metal: Path, air: Path, resource: Path, root: Path) -> None:
    root.mkdir(parents=True, exist_ok=True)
    bin_dir = root / "bin"
    bin_dir.mkdir(parents=True, exist_ok=True)
    shutil.copy2(metal, bin_dir / "metal")
    shutil.copy2(air, bin_dir / "air-lld")
    for path in (bin_dir / "metal", bin_dir / "air-lld"):
        path.chmod(path.stat().st_mode | 0o111)
    link = bin_dir / "metallib"
    link.unlink(missing_ok=True)
    link.symlink_to("air-lld")
    if resource.is_dir():
        destination = root / "lib/clang"
        if destination.exists():
            shutil.rmtree(destination)
        shutil.copytree(resource, destination)
    (root / "version.txt").write_text(f"MetalToolchain {VERSION}\n", encoding="utf-8")


def install(accept_license: bool = False, root: Path | None = None,
            url: str = URL, sha256: str = SHA256, key: str = KEY,
            progress=None) -> Path:
    if not accept_license:
        raise ToolchainError("Apple's Metal Toolchain licence must be accepted first")
    root = Path(root or default_root())
    ipsw = os.environ.get("S2A_IPSW") or shutil.which("ipsw")
    if not ipsw:
        raise ToolchainError("ipsw is required to decrypt Apple's MetalToolchain asset")
    root.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="s2arm-metal-", dir=root.parent) as temporary:
        work = Path(temporary)
        asset = work / "asset.aar"
        _download(url, asset, sha256, progress)
        _run([ipsw, "ota", "extract", str(asset), "--key-val", key, "-o", str(work / "unpack")])
        dmg = _find_one(work / "unpack", "**/*.dmg")
        metal, resource = _extract_minimal(dmg, work)
        air = metal.parent / "air-lld"
        _install(metal, air, resource, root)
    return root


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("command", choices=("install", "check", "path"))
    parser.add_argument("--accept-license", action="store_true")
    parser.add_argument("--from-directory", type=Path)
    parser.add_argument("--root", type=Path)
    parser.add_argument("--url", default=URL)
    parser.add_argument("--sha256", default=SHA256)
    parser.add_argument("--key", default=KEY)
    args = parser.parse_args(argv)
    try:
        if args.command == "path":
            print(default_root() if args.root is None else args.root)
            return 0
        if args.command == "check":
            root = args.root or default_root()
            print(f"{root}: {'ok' if available(root) else 'missing'}")
            return 0 if available(root) else 1
        if args.from_directory:
            root = install_from_directory(args.from_directory, args.root)
        else:
            root = install(args.accept_license, args.root, args.url, args.sha256, args.key)
        print(root)
        return 0
    except (ToolchainError, OSError, urllib.error.URLError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())