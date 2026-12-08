#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
"""Back-key / close regression for Android panels (method boundary, not a UI simulator).
Extracts the production LibraryActivity closePanel/togglePanel and MainActivity onGameBack unchanged,
compiles them against fake views and a fake OnBackInvokedDispatcher, and checks:
- library panel: open registers exactly one back callback and shows the scrim; back / close button / scrim
  all route to closePanel, which hides panel + scrim and unregisters; switching sections keeps it open;
  closePanel on a closed panel does nothing;
- in game: back while editing touch buttons cancels the edit (endTouchEdit + loadTouchLayout), otherwise stops;
- manifest: library, main and game activities opt in to enableOnBackInvokedCallback (Android 13+ ignores the callback without it).
Real gesture dispatch and drawing need device validation.
"""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


def method(source, signature):
    if source.count(signature) != 1:
        raise ValueError(f'expected exactly one production method: {signature}')
    begin = source.index(signature)
    brace = source.index('{', begin)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[begin:end]


SCAFFOLD = r'''
import java.util.*;
class android {
    static class view {
        static class View {
            static final int VISIBLE=0, GONE=8;
            int visibility=GONE;
            void setVisibility(int v) { visibility=v; }
        }
    }
    static class window {
        interface OnBackInvokedCallback { void onBackInvoked(); }
        static class OnBackInvokedDispatcher {
            static final int PRIORITY_DEFAULT=0;
            final List<OnBackInvokedCallback> stack=new ArrayList<>();
            void registerOnBackInvokedCallback(int priority, OnBackInvokedCallback cb) { stack.add(cb); }
            void unregisterOnBackInvokedCallback(OnBackInvokedCallback cb) { stack.remove(cb); }
            /** 系统返回：有登记的回调就交给最后登记的那个，否则走默认（退出本页） */
            boolean back() { if (stack.isEmpty()) return false; stack.get(stack.size()-1).onBackInvoked(); return true; }
        }
    }
}
class Params { int marginEnd; void setMarginEnd(int m) { marginEnd=m; } }
class Notice { Params params; void setLayoutParams(Params p) { params=p; } }
class Shelf { String selectedId() { return "g"; } }
class TouchPad { boolean editing; boolean editing() { return editing; } }
public class PanelBackFixture {
    static class LibraryFixture {
        static final int PANEL_APP=0, PANEL_GAME=1;
        int panelShown=-1; boolean panelBackRegistered; int panelWidth=600;
        android.view.View appSection=new android.view.View(), gameSection=new android.view.View(),
            moreScroll=new android.view.View(), scrim=new android.view.View();
        Params noticeParams=new Params(); Notice notice=new Notice(); Shelf shelf=new Shelf();
        int modsOpened;
        void openMods(String id) { modsOpened++; }
        final android.window.OnBackInvokedDispatcher dispatcher=new android.window.OnBackInvokedDispatcher();
        android.window.OnBackInvokedDispatcher getOnBackInvokedDispatcher() { return dispatcher; }
        @@PANEL_BACK@@
        @@CLOSE@@
        @@TOGGLE@@
    }
    static class GameFixture {
        TouchPad touchPad=new TouchPad();
        List<String> events=new ArrayList<>();
        void endTouchEdit() { touchPad.editing=false; events.add("end_edit"); }
        void loadTouchLayout() { events.add("load_layout"); }
        void stopGame(String why, boolean user) { events.add("stop"); }
        @@GAME_BACK@@
    }
    static int fails;
    static void check(boolean ok, String what) { if (!ok) { fails++; System.out.println("✗ " + what); } }
    static boolean shown(android.view.View v) { return v.visibility==android.view.View.VISIBLE; }
    public static void main(String[] args) {
        LibraryFixture l=new LibraryFixture();
        check(!l.dispatcher.back(), "panel closed: back is not taken (page goes back as usual)");
        l.closePanel();
        check(l.panelShown==-1 && !shown(l.moreScroll) && l.dispatcher.stack.isEmpty(), "closePanel on a closed panel does nothing");
        l.togglePanel(LibraryFixture.PANEL_APP);
        check(shown(l.moreScroll) && shown(l.scrim) && shown(l.appSection) && !shown(l.gameSection), "open app panel: panel, scrim and app section shown");
        check(l.dispatcher.stack.size()==1, "open: exactly one back callback registered");
        check(l.noticeParams.marginEnd==l.panelWidth, "open: notice leaves room for the panel");
        l.togglePanel(LibraryFixture.PANEL_GAME);
        check(shown(l.moreScroll) && shown(l.scrim) && shown(l.gameSection) && !shown(l.appSection) && l.modsOpened==1, "switch section: panel stays open on game section and reloads it");
        check(l.dispatcher.stack.size()==1, "switch section: still one back callback");
        check(l.dispatcher.back(), "back with panel open is taken by the panel");
        check(l.panelShown==-1 && !shown(l.moreScroll) && !shown(l.scrim), "back closes panel and scrim");
        check(l.dispatcher.stack.isEmpty() && !l.panelBackRegistered, "back: callback unregistered, next back leaves the page");
        check(l.noticeParams.marginEnd==0, "closed: notice gets its full width back");
        l.togglePanel(LibraryFixture.PANEL_APP); l.togglePanel(LibraryFixture.PANEL_APP);
        check(!shown(l.moreScroll) && l.dispatcher.stack.isEmpty(), "same round button again closes and unregisters");
        l.togglePanel(LibraryFixture.PANEL_APP); l.closePanel();
        check(!shown(l.moreScroll) && !shown(l.scrim) && l.dispatcher.stack.isEmpty(), "close button / scrim path (closePanel) closes and unregisters");

        GameFixture g=new GameFixture(); g.touchPad.editing=true; g.onGameBack();
        check(g.events.equals(List.of("end_edit","load_layout")), "in game, back while editing touch buttons cancels the edit only: " + g.events);
        g.events.clear(); g.onGameBack();
        check(g.events.equals(List.of("stop")), "in game, back when not editing stops the game: " + g.events);
        g.touchPad=null; g.events.clear(); g.onGameBack();
        check(g.events.equals(List.of("stop")), "in game, back without touch pad stops the game: " + g.events);
        if (fails==0) System.out.println("PASS: library panel back/close-button/scrim close and unregister; in-game back cancels touch edit first");
        System.out.println("BOUNDARY: actual source methods with fake views and dispatcher; real gesture dispatch and drawing need device validation");
        System.exit(fails==0 ? 0 : 1);
    }
}
'''


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--root', default=str(Path(__file__).resolve().parents[1]))
    p.add_argument('--javac', default=shutil.which('javac') or 'javac')
    p.add_argument('--java', default=shutil.which('java') or 'java')
    a = p.parse_args()
    app = Path(a.root) / 'app/src/main'
    src = app / 'java/org/s2arm/android'
    lib = (src / 'LibraryActivity.java').read_text(encoding='utf-8')
    game = (src / 'MainActivity.java').read_text(encoding='utf-8')
    bad = []
    # 三种关法同一个入口：返回回调、「✕ 关闭」、遮罩都指向 closePanel
    field = re.search(r'private final android\.window\.OnBackInvokedCallback panelBack = [^;]+;', lib)
    if not field or 'this::closePanel' not in field.group(0):
        bad.append('panelBack callback must be this::closePanel')
    for what, pat in (('close button', r'closePanel\.setOnClickListener\(v -> closePanel\(\)\)'),
                      ('scrim', r'scrim\.setOnClickListener\(v -> closePanel\(\)\)')):
        if not re.search(pat, lib):
            bad.append(f'{what} must call closePanel()')
    manifest = (app / 'AndroidManifest.xml').read_text(encoding='utf-8')
    # 游戏实际跑在 GameActivity（:game 进程，继承 MainActivity）：只声明 MainActivity 时游戏里返回仍直接结束（12-05 vivo 实测）
    for act in ('.LibraryActivity', '.MainActivity', '.GameActivity'):
        m = re.search(r'<activity\b[^>]*android:name="' + re.escape(act) + r'"[^>]*>', manifest, re.S)
        if not m or 'android:enableOnBackInvokedCallback="true"' not in m.group(0):
            bad.append(f'{act} must declare android:enableOnBackInvokedCallback="true"')
    for b in bad:
        print('✗ ' + b)
    harness_src = (SCAFFOLD
                   .replace('@@PANEL_BACK@@', field.group(0).replace('private ', '') if field else '')
                   .replace('@@CLOSE@@', method(lib, 'private void closePanel()'))
                   .replace('@@TOGGLE@@', method(lib, 'private void togglePanel(int section)'))
                   .replace('@@GAME_BACK@@', method(game, 'private void onGameBack()')))
    with tempfile.TemporaryDirectory(prefix='s2a-panel-back-') as temp:
        harness = Path(temp) / 'PanelBackFixture.java'
        harness.write_text(harness_src, encoding='utf-8')
        subprocess.run([a.javac, '-encoding', 'UTF-8', '-d', temp, str(harness)], check=True)
        rc = subprocess.run([a.java, '-cp', temp, 'PanelBackFixture']).returncode
    return 1 if bad or rc else 0


if __name__ == '__main__':
    sys.exit(main())
