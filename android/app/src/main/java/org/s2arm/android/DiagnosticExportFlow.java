// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
package org.s2arm.android;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import java.nio.file.Path;

/**
 * 报修页的两条退路「导出诊断包…」「保存到文件…」（ReportDialog.show 的 export / save）：游戏库（LibraryActivity）
 * 和游戏内（MainActivity，:game 进程）同一份。打包在后台线程（DiagnosticExport），分享走系统分享面板，
 * 保存先开系统「新建文档」，回来后 save(...) 把包拷进玩家选的位置。原始异常串只进日志，界面只给玩家句。
 */
final class DiagnosticExportFlow {
    private DiagnosticExportFlow() {}

    /** 调用方怎么显示忙碌和结果、等系统文件选择器回来时记下存哪一份。 */
    interface Host {
        void busy(boolean busy);
        void say(String text);
        void pendingSave(String name);
    }

    static void export(Activity activity, boolean saveToFile, int saveRequest, Host host) {
        host.busy(true);
        host.say(activity.getString(R.string.export_diagnostics_running));
        android.content.Context app = activity.getApplicationContext();
        new Thread(() -> {
            Path bundle = null;
            try {
                bundle = DiagnosticExport.run(app);
            } catch (java.io.IOException | RuntimeException e) {
                android.util.Log.e("S2Arm", "Diagnostics export failed: " + e);   // 原始串只进日志
            }
            Path done = bundle;
            activity.runOnUiThread(() -> {
                if (activity.isDestroyed()) return;
                host.busy(false);
                if (done == null) {
                    host.say(activity.getString(R.string.export_diagnostics_failed));
                    return;
                }
                if (saveToFile) {
                    String name = done.getFileName().toString();
                    host.pendingSave(name);
                    Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                        .setType("application/zip").putExtra(Intent.EXTRA_TITLE, name);
                    activity.startActivityForResult(create, saveRequest);
                    return;
                }
                Uri uri = DiagnosticShareProvider.uri(activity, done);
                Intent send = new Intent(Intent.ACTION_SEND).setType("application/zip")
                    .putExtra(Intent.EXTRA_STREAM, uri).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                send.setClipData(android.content.ClipData.newRawUri(done.getFileName().toString(), uri));
                host.say(activity.getString(R.string.export_diagnostics_done, done.getFileName().toString()));
                activity.startActivity(Intent.createChooser(send, activity.getString(R.string.export_diagnostics)));
            });
        }, "s2a-diag-export").start();
    }

    /** Copies the exported bundle into the document the player created in the system file picker. */
    static void save(Activity activity, Uri target, String name, java.util.function.Consumer<String> say) {
        android.content.Context app = activity.getApplicationContext();
        new Thread(() -> {
            boolean saved = false;
            try {
                DiagnosticBundleWriter.saveBundle(DiagnosticShareProvider.directory(app), name,
                    mode -> app.getContentResolver().openOutputStream(target, mode));
                saved = true;
            } catch (java.io.IOException | RuntimeException e) {
                android.util.Log.e("S2Arm", "Diagnostics save failed: " + e);   // 原始串只进日志
            }
            boolean done = saved;
            activity.runOnUiThread(() -> {
                if (activity.isDestroyed()) return;
                say.accept(done ? activity.getString(R.string.save_diagnostics_done, name) : activity.getString(R.string.save_diagnostics_failed));
            });
        }, "s2a-diag-save").start();
    }
}
