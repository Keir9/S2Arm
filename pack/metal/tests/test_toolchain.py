# SPDX-License-Identifier: Apache-2.0
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "pack"))
from metal import toolchain


class ToolchainLayout(unittest.TestCase):
    def test_normalizes_an_existing_toolchain(self):
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "Metal.xctoolchain/usr/metal/32023"
            (source / "bin").mkdir(parents=True)
            (source / "lib/clang/32023/include").mkdir(parents=True)
            (source / "lib/clang/32023/lib/darwin").mkdir(parents=True)
            (source / "bin/metal").write_bytes(b"metal")
            (source / "bin/air-lld").write_bytes(b"air")
            (source / "lib/clang/32023/include/metal_stdlib").write_text("", encoding="utf-8")
            (source / "lib/clang/32023/lib/darwin/libmetal_rt_osx.a").write_bytes(b"rt")
            (source / "lib/clang/32023/lib/darwin/libmetal_rt_ios.a").write_bytes(b"rt-ios")
            destination = Path(temporary) / "out"
            root = toolchain.install_from_directory(Path(temporary) / "Metal.xctoolchain", destination)
            self.assertTrue((root / "bin/metal").is_file())
            self.assertTrue((root / "bin/metallib").is_symlink())
            self.assertTrue((root / "lib/clang/32023/include/metal_stdlib").is_file())
            # iOS 目标要 libmetal_rt_ios.a：_extract_minimal 必须整份 clang 资源，不能只挑 osx
            self.assertTrue((root / "lib/clang/32023/lib/darwin/libmetal_rt_ios.a").is_file())

    def test_refuses_unless_licence_accepted(self):
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaises(toolchain.ToolchainError):
                toolchain.install(False, Path(temporary) / "out")


if __name__ == "__main__":
    unittest.main()
