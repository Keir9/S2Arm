# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""11-29 新候选「游戏库离线」验收：游戏库文件夹在作业中途被挪走 / 改名 / 删掉，作业层不把库根建回原处（core.make_dirs）。
期望按规则手写：三种消失方式各跑一遍——往库里建目录报 library_offline、原路径一直不存在；私有目录照常建；
建库（create_root）照常把玩家选的文件夹建出来。解内置引擎退回私有目录见 test_engine_heal（同样三种）。"""
import os
import shutil

from jobcase import JobCase

import layout
from core import Context, Failure, make_dirs


def gone(lib, how):
    """让游戏库按 how 消失：moved = 挪进别的文件夹、renamed = 原地改名、deleted = 删掉"""
    if how == "moved":
        (lib.parent / "elsewhere").mkdir(exist_ok=True)
        os.rename(lib, lib.parent / "elsewhere" / lib.name)
    elif how == "renamed":
        os.rename(lib, lib.with_name(lib.name + " 改名"))
    else:
        shutil.rmtree(lib)


class LibraryGoneTests(JobCase):
    def test_make_dirs_never_recreates_a_vanished_library(self):
        for how in ("moved", "renamed", "deleted"):
            with self.subTest(how):
                c = Context(dict(self.request, taskId=f"gone-{how}", operation="catalog"))
                lib = c.library
                self.assertTrue(lib.is_dir())
                gone(lib, how)
                for target in (lib / "games" / "x" / "cache", layout.games_root(c, lib) / "y"):
                    with self.assertRaises(Failure) as e:
                        make_dirs(target)
                    self.assertEqual(e.exception.code, "library_offline")
                self.assertFalse(lib.exists())
                self.assertTrue(make_dirs(c.private / "cache" / how / "a").is_dir())   # 私有目录照常建
                make_dirs(lib, create_root=True)   # 建库：玩家选的文件夹，照常建出来（下一轮用例要它在）
                self.assertTrue(lib.is_dir())

