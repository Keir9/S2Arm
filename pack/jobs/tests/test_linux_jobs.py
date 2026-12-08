# SPDX-License-Identifier: Apache-2.0
"""Linux 作业层（只出安卓包）：作业环境只用随包运行时（launchers/linux/bundle_runtime_linux.py：Runtime/{python/bin, zstd, s2arm_env.sh}）、
预编件在引擎 Binaries/Prepare，读取器取预编 nx_unpack。期望按随包布局手写，不跑被测实现推；每条带负对照。"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

JOBS = Path(__file__).resolve().parents[1]
ROOT = JOBS.parents[1]
sys.path.insert(0, str(JOBS))
import core
import toolchain
import jobcase

ENV_SCRIPT = ROOT / "launchers/linux/s2arm_env.sh"


class SysView:
    """只给被测模块看的 sys：platform 换成给定值，其余转给真 sys（不改全进程的 sys.platform）"""
    def __init__(self, platform):
        self.platform = platform

    def __getattr__(self, key):
        return getattr(sys, key)


def negctl(case):
    """反证那段的输出包进负对照标记（tools/test_wired_lint.py：门禁红步摘要据此剔除按设计红出的行）"""
    print('【负对照开始】', flush=True)
    case.addCleanup(print, '【负对照结束】', flush=True)


def script_runtime_dirs(text):
    """s2arm_env.sh 的 PATH 行里随包运行时下的目录（$S2A_RUNTIME/<目录>），按出现顺序"""
    line = next(l for l in text.splitlines() if l.startswith('export PATH='))
    return [p[len("$S2A_RUNTIME/"):] for p in line[len('export PATH="'):-1].split(":") if p.startswith("$S2A_RUNTIME/")]


class RuntimeEnv(unittest.TestCase):
    def test_values(self):
        env = core.linux_runtime_env("/opt/S2Arm/Runtime", "/opt/S2Arm/Engine")
        self.assertEqual(env, dict(PATH="/opt/S2Arm/Runtime/python/bin:/opt/S2Arm/Runtime/zstd:/usr/bin:/bin:/usr/sbin:/sbin",
                                   S2A_BASH="/bin/bash", PYTHONUTF8="1", LC_ALL="C.UTF-8",
                                   S2A_PREBUILT_TOOLS="/opt/S2Arm/Engine/Binaries/Prepare"))

    def test_same_path_as_env_script(self):
        # 作业环境（core.linux_runtime_env）与随包 s2arm_env.sh（启动器起作业先 source）同一份随包目录：两处各写一遍，这里核一致
        self.assertEqual(script_runtime_dirs(ENV_SCRIPT.read_text(encoding="utf-8")), ["python/bin", "zstd"])
        self.assertEqual(core.LINUX_RUNTIME_PATH, ["python/bin", "zstd"])
        negctl(self)
        # 负对照：脚本多放一个目录（原 PR 的 $S2A_RUNTIME/tools）→ 比对红
        bad = 'export PATH="$S2A_RUNTIME/python/bin:$S2A_RUNTIME/tools:$S2A_RUNTIME/zstd:$PATH"\n'
        self.assertNotEqual(script_runtime_dirs(bad), core.LINUX_RUNTIME_PATH)

    def test_env_script_has_no_apple_toolchain(self):
        # Linux 只出安卓：环境脚本不设 Darling / Metal 工具链任何一项
        words = ("DARLING", "METAL", "darling-metal")
        self.assertEqual([w for w in words if w in ENV_SCRIPT.read_text(encoding="utf-8")], [])
        negctl(self)
        # 负对照：原 PR 版的两行 → 判据红
        pr = 'export S2A_METAL_SHIM="$S2A_ENGINE/tools/darling-metal"\nexport S2A_DARLING_INSTALL="$R/darling"\n'
        self.assertEqual([w for w in words if w in pr], list(words))

    @unittest.skipIf(os.name == "nt", "要 /bin/sh")
    def test_env_script_really_runs(self):
        """照启动器的起法（EnvironmentProbe.Arguments 的 /bin/sh 那支）source 一次：路径都从 Runtime 推，PATH 最前是随包 python / zstd。期望手写"""
        with tempfile.TemporaryDirectory() as t:
            app = Path(t, "S2 Arm 应用").resolve(); (app / "Runtime").mkdir(parents=True)
            (app / "Runtime/s2arm_env.sh").write_text(ENV_SCRIPT.read_text(encoding="utf-8"), encoding="utf-8")
            p = subprocess.run(["/bin/sh", "-c", '. "$S2A_UI_RUNTIME/s2arm_env.sh" && printf "%s\\n" "$S2A_ENGINE" "$S2A_FONTS" "$S2A_BASH" "$PYTHONNOUSERSITE" "${PYTHONHOME:-无}" "$PATH"'],
                               capture_output=True, text=True, env={"PATH": "/usr/bin:/bin", "PYTHONHOME": "/elsewhere", "S2A_UI_RUNTIME": str(app / "Runtime")})
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(p.stdout.splitlines(), [str(app / "Engine"), str(app / "Fonts"), "/bin/bash", "1", "无",
                                                 f"{app}/Runtime/python/bin:{app}/Runtime/zstd:/usr/bin:/bin"])


class ContextEnv(unittest.TestCase):
    """Context.env()：Linux 上 resources/Runtime 有 s2arm_env.sh → 随包运行时环境（预编件在引擎里）；没有 → 照旧源码树环境（不设预编件）"""
    def env(self, root, platform, with_script=True):
        res = root / "app"; (res / "Runtime").mkdir(parents=True, exist_ok=True)
        if with_script:
            (res / "Runtime/s2arm_env.sh").write_text("", encoding="utf-8")
        c = jobcase.fake_context(root, r={"resources": str(res)}, default_developer=None)
        with patch.object(core, "sys", SysView(platform)):
            return core.Context.env(c), res

    def test_linux_bundle(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t)
            env, res = self.env(root, "linux")
            self.assertEqual(env["S2A_PREBUILT_TOOLS"], str(root / "engine/Binaries/Prepare"))
            self.assertEqual(env["PATH"].split(os.pathsep)[:2], [str(res / "Runtime/python/bin"), str(res / "Runtime/zstd")])
            self.assertEqual(env["S2A_BASH"], "/bin/bash")
            negctl(self)
            # 负对照：没有 s2arm_env.sh（源码树）/ 不是 Linux（Mac 上同样布局）→ 不走随包分支、不设预编件
            for platform, script in (("linux", False), ("darwin", True)):
                with self.subTest(platform=platform, script=script):
                    other, _ = self.env(Path(t, platform + str(script)), platform, script)
                    self.assertNotIn("S2A_PREBUILT_TOOLS", other)


class Reader(unittest.TestCase):
    """Linux 发版同 Windows 只带预编 nx_unpack（launchers/linux/bundle_prepare_linux.py）：在就用；不在（源码树）照 Mac 往下走内置件 / 现编，不报 Windows 杀毒那句"""
    def setUp(self):
        self.t = Path(tempfile.mkdtemp()); self.addCleanup(lambda: __import__("shutil").rmtree(self.t, ignore_errors=True))
        self.diags = []
        self.c = types.SimpleNamespace(engine=self.t, diagnostic=lambda message, **kw: self.diags.append(dict(kw, message=message)))
        self.d = self.t / "Binaries/Prepare/nx_unpack"; self.d.mkdir(parents=True)
        fake = types.SimpleNamespace(nx_unpack_id=lambda: "abc123abc123")
        mods = patch.dict(sys.modules, {"pack.orch.oneclick_win": fake, "pack.orch": types.SimpleNamespace(oneclick_win=fake)})
        mods.start(); self.addCleanup(mods.stop)

    def test_prebuilt_used(self):
        (self.d / "nx_unpack").write_bytes(b"x"); (self.d / ".src_digest").write_text("abc123abc123\n")
        with patch.object(toolchain, "sys", SysView("linux")):
            self.assertEqual(toolchain.reader(self.c), self.d / "nx_unpack")
        self.assertEqual(self.diags, [])
        negctl(self)
        # 负对照：改前（只认 Windows）在 Linux 上不认预编件，落到 Mac 的内置件取法
        with patch.object(toolchain, "sys", SysView("darwin")), patch("embedded.artifact", return_value=Path("/mac/Reader")):
            self.assertEqual(toolchain.reader(self.c), Path("/mac/Reader/nx_unpack"))

    def test_missing_falls_through_not_windows_failure(self):
        with patch.object(toolchain, "sys", SysView("linux")), patch("embedded.artifact", return_value=Path("/bundled/Reader")):
            self.assertEqual(toolchain.reader(self.c), Path("/bundled/Reader/nx_unpack"))


if __name__ == "__main__":
    unittest.main()
