// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
package org.s2arm.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Typeface;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.util.Set;

/**
 * 游戏库「社区补丁…」（#528 第 13 项）的安卓这一层；读表、分组、开关口径在 CommunityPatches。
 * <ul>
 * <li>每款游戏的选择存在偏好 cpatch（键 = 程序号；没有这个键 = 没选过）。</li>
 * <li>起局时库页把这款的值放进启动 intent（同 AndroidLdnSettings：游戏在 :game 进程，偏好不跨进程刷新），
 *     :game 进程起宿主前设 S2A_CPATCH_ON（runtime/src/cpatch.c 读），一个进程只设一次。没选过不设，交运行时按表缺省；
 *     调试环境通道在这之后设，照样能盖。</li>
 * <li>表和起局读的是同一份：模块所在目录的 cpatch.tsv（APK 里的模块读 App 自己的资源，否则读这款的内容目录）。包里没有就不显示入口。</li>
 * </ul>
 */
final class CommunityPatchSettings {
    private static final String PREFS = "cpatch";
    static final String EXTRA = "org.s2arm.android.CPATCH_ON";
    static final String TABLE = "cpatch.tsv";
    private static boolean applied;

    private CommunityPatchSettings() {}

    private static SharedPreferences preferences(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    /** 这款存的值：null = 没选过；none = 全关；逗号串 = 只开这些。 */
    static String saved(Context context, String titleId) {
        return preferences(context).getString(titleId, null);
    }

    static void copyToLaunch(Context context, Intent intent, String titleId) {
        String value = titleId == null ? null : saved(context, titleId);
        if (value != null) intent.putExtra(EXTRA, value);
    }

    /** :game 进程起宿主前调一次（同 AndroidLdnSettings.apply）：intent 带了这款的选择就设 S2A_CPATCH_ON，没带不动。 */
    static synchronized void apply(Intent intent) {
        if (applied) return;
        applied = true;
        String value = intent != null ? intent.getStringExtra(EXTRA) : null;
        if (value == null) return;
        try {
            Os.setenv("S2A_CPATCH_ON", value, true);
        } catch (ErrnoException error) {
            throw new IllegalStateException("Cannot set S2A_CPATCH_ON", error);
        }
        Log.i("S2Arm", "Community patches: S2A_CPATCH_ON=" + value);
    }

    /** 这款包里的社区补丁表原文；包里没有 → null。 */
    static String table(Context context, String titleId) throws IOException, BootContract.BadGame {
        File gameRoot = new File(context.getFilesDir(), "games/" + titleId);
        BootContract.Game game = BootContract.open(gameRoot);
        if (!titleId.equals(game.titleId)) throw new IOException("the selected game identity changed");
        String image = game.modules.get(0).image;
        String dir = image.substring(0, image.lastIndexOf('/') + 1);
        if (game.hasApkModules()) {
            try (InputStream in = context.getAssets().open(game.apk.assetRoot + "/" + dir + TABLE)) {
                return new String(in.readAllBytes(), StandardCharsets.UTF_8);
            } catch (FileNotFoundException missing) {
                return null;
            }
        }
        File file = new File(game.contentDir(gameRoot), dir + TABLE);
        if (!Files.isRegularFile(file.toPath(), LinkOption.NOFOLLOW_LINKS)) return null;
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
    }

    /** 补丁页：按组列开关，拨了马上存；下次起局生效（同 iOS 社区补丁页 ios/cpatch_settings.m）。 */
    static void show(Activity activity, String titleId, CommunityPatches.Table table) {
        CommunityPatches.Strings strings = key -> activity.getString(CommunityPatchStrings.id(key));
        float density = activity.getResources().getDisplayMetrics().density;
        int pad = Math.round(16 * density);
        LinearLayout content = new LinearLayout(activity);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(pad, pad / 2, pad, pad);
        TextView notice = new TextView(activity);
        notice.setText(R.string.cpatch_notice);
        notice.setTextSize(13);
        content.addView(notice);
        Set<String> on = CommunityPatches.enabled(table, saved(activity, titleId));
        for (CommunityPatches.Group group : table.groups) {
            TextView header = new TextView(activity);
            header.setText(CommunityPatches.resolve(group.title(), strings));
            header.setTypeface(Typeface.DEFAULT_BOLD);
            header.setPadding(0, pad, 0, pad / 4);
            content.addView(header);
            for (CommunityPatches.Item item : group.items) {
                Switch toggle = new Switch(activity);
                toggle.setText(CommunityPatches.resolve(item.title, strings));
                toggle.setChecked(on.contains(item.ident));
                toggle.setOnCheckedChangeListener((button, checked) -> {
                    String now = CommunityPatches.set(table, saved(activity, titleId), item.ident, checked);
                    preferences(activity).edit().putString(titleId, now).apply();
                    Log.i("S2Arm", "Community patches for " + titleId + ": " + now);
                });
                content.addView(toggle);
                TextView detail = new TextView(activity);
                String license = !item.license.isEmpty() && !item.license.startsWith("none") ? item.license : activity.getString(R.string.cpatch_license_none);
                detail.setText(activity.getString(R.string.cpatch_item_detail, item.name,
                    activity.getString(item.verified ? R.string.cpatch_tag_verified : R.string.cpatch_tag_unverified), license, ""));
                detail.setTextSize(12);
                detail.setPadding(0, 0, 0, pad / 2);
                content.addView(detail);
            }
        }
        TextView footer = new TextView(activity);
        footer.setText(R.string.cpatch_footer);
        footer.setTextSize(12);
        footer.setPadding(0, pad / 2, 0, 0);
        content.addView(footer);
        ScrollView scroll = new ScrollView(activity);
        scroll.addView(content);
        new AlertDialog.Builder(activity).setTitle(R.string.cpatch_title).setView(scroll)
            .setPositiveButton(android.R.string.ok, null).show();
    }
}
