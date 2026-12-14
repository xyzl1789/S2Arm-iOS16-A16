// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
package org.s2arm.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.net.Uri;
import android.text.Editable;
import android.text.InputFilter;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.Log;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.IOException;
import java.nio.file.Path;

/**
 * The library's "Report a problem" page (as iOS s2a_diag_report / upload_zip): one required line about what happened,
 * then pack (DiagnosticExport with that line as the manifest note) and upload (DiagReport) on a background thread;
 * success shows the short code with Copy code / Post on GitHub, failure says why and offers Try again. Export / Save
 * to file stay on the page as the way out when uploading does not work. The log gets the note's length, never its text.
 */
final class ReportDialog {
    private ReportDialog() {}

    static void show(Activity activity, Runnable export, Runnable save) {
        int pad = Math.round(16 * activity.getResources().getDisplayMetrics().density);
        LinearLayout content = new LinearLayout(activity);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(pad, pad, pad, pad);
        TextView intro = new TextView(activity);
        intro.setText(R.string.report_message);
        content.addView(intro);
        EditText note = new EditText(activity);
        note.setHint(R.string.report_placeholder);
        note.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        note.setMinLines(2);
        note.setFilters(new InputFilter[] {new InputFilter.LengthFilter(DiagReport.MAX_NOTE_CHARS)});
        content.addView(note);
        Button upload = new Button(activity);
        upload.setText(R.string.report_upload);
        upload.setEnabled(false);   // 必填（同 iOS 11-19）：空着点不了，写一个字就亮
        content.addView(upload);
        ProgressBar spinner = new ProgressBar(activity);
        spinner.setIndeterminate(true);
        spinner.setVisibility(View.GONE);
        content.addView(spinner);
        TextView state = new TextView(activity);
        state.setVisibility(View.GONE);
        content.addView(state);
        TextView code = new TextView(activity);
        code.setTextSize(32);
        code.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        code.setTextIsSelectable(true);
        code.setVisibility(View.GONE);
        content.addView(code);
        Button copy = new Button(activity), post = new Button(activity), retry = new Button(activity);
        copy.setText(R.string.report_copy);
        post.setText(R.string.report_post);
        retry.setText(R.string.report_retry);
        for (Button b : new Button[] {post, copy, retry}) { b.setVisibility(View.GONE); content.addView(b); }
        TextView fallback = new TextView(activity);
        fallback.setText(R.string.report_fallback);
        fallback.setPadding(0, pad, 0, 0);
        content.addView(fallback);
        Button exportButton = new Button(activity), saveButton = new Button(activity);
        exportButton.setText(R.string.export_diagnostics);
        saveButton.setText(R.string.save_diagnostics);
        content.addView(exportButton);
        content.addView(saveButton);
        ScrollView scroll = new ScrollView(activity);
        scroll.addView(content);
        AlertDialog dialog = new AlertDialog.Builder(activity).setTitle(R.string.report_title).setView(scroll)
            .setNegativeButton(R.string.report_close, null).create();
        dialog.setCanceledOnTouchOutside(false);   // 写到一半点到外面不丢
        DiagReport.Upload[] running = {null};
        Path[] packed = {null};
        dialog.setOnDismissListener(d -> { if (running[0] != null) running[0].cancel(); });

        note.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            @Override public void onTextChanged(CharSequence s, int start, int before, int count) {}
            @Override public void afterTextChanged(Editable s) { upload.setEnabled(running[0] == null && DiagReport.noteOk(s)); }
        });
        String version = version(activity), client = DiagReport.clientTag(version);
        android.content.Context app = activity.getApplicationContext();
        Runnable[] start = {null};
        start[0] = () -> {
            String text = note.getText().toString().strip();
            if (!DiagReport.noteOk(text) || running[0] != null) return;
            DiagReport.Upload handle = new DiagReport.Upload();
            running[0] = handle;
            note.setEnabled(false);   // 这份包里写的就是这一句：重试传同一份包
            upload.setEnabled(false);
            retry.setVisibility(View.GONE);
            spinner.setVisibility(View.VISIBLE);
            state.setVisibility(View.VISIBLE);
            state.setText(packed[0] == null ? R.string.report_packing : R.string.report_uploading);
            Log.i("S2Arm", "故障报修：开始（玩家写了说明，" + text.length() + " 字）");
            new Thread(() -> {
                Path zip = packed[0];
                String packFailure = null;
                if (zip == null) {
                    try {
                        zip = DiagnosticExport.run(app, text);
                    } catch (IOException | RuntimeException e) {
                        packFailure = e.getMessage() != null ? e.getMessage() : e.getClass().getSimpleName();
                    }
                    if (zip != null) activity.runOnUiThread(() -> state.setText(R.string.report_uploading));
                }
                DiagReport.Outcome outcome = zip == null ? null : DiagReport.send(zip, client, handle);
                Path done = zip;
                String failure = packFailure;
                activity.runOnUiThread(() -> {
                    running[0] = null;
                    packed[0] = done;
                    spinner.setVisibility(View.GONE);
                    if (activity.isDestroyed() || !dialog.isShowing()) return;
                    if (outcome == null) {   // 打包没成：说原因，「再试一次」重新打包
                        Log.w("S2Arm", "故障报修：诊断包没打成（" + failure + "）");
                        state.setText(R.string.export_diagnostics_failed);   // 原始串只进上面那行日志
                        retry.setVisibility(View.VISIBLE);
                        return;
                    }
                    if (outcome.kind == DiagReport.Kind.OK) {
                        Log.i("S2Arm", "故障报修：已上传，短码 " + outcome.code + "（第 " + outcome.attempts + " 次）");
                        code.setText(outcome.code);
                        code.setVisibility(View.VISIBLE);
                        state.setText(activity.getString(R.string.report_done_message, DiagReport.REPO));
                        post.setVisibility(View.VISIBLE);
                        copy.setVisibility(View.VISIBLE);
                        post.setOnClickListener(v -> openIssue(activity, outcome.code, version));
                        copy.setOnClickListener(v -> copyCode(activity, outcome.code));
                        return;
                    }
                    Log.w("S2Arm", "故障报修：上传没成（" + outcome.kind + "，HTTP " + outcome.status + " " + outcome.error + " " + outcome.detail
                        + (outcome.message.isEmpty() ? "" : " 服务端：" + outcome.message) + "）");
                    state.setText(activity.getString(R.string.report_fail_title) + "\n" + failText(activity, outcome));
                    retry.setVisibility(View.VISIBLE);
                });
            }, "s2a-diag-report").start();
        };
        upload.setOnClickListener(v -> start[0].run());
        retry.setOnClickListener(v -> start[0].run());
        exportButton.setOnClickListener(v -> { dialog.dismiss(); export.run(); });
        saveButton.setOnClickListener(v -> { dialog.dismiss(); save.run(); });
        dialog.show();
    }

    /**
     * The failure sentence: what happened + what to do next. Wording follows ios/diag.m post_zip, except that Android
     * shows no codes: the raw network error, the service's error code / message and the HTTP status go to the log line
     * above only (player-sentence rule; iOS still shows "(too_large)" / "HTTP 503").
     */
    static String failText(Activity activity, DiagReport.Outcome o) {
        switch (o.kind) {
            case NETWORK: return activity.getString(R.string.report_fail_network);
            case TIMEOUT: return activity.getString(R.string.report_fail_timeout, (int) (DiagReport.TOTAL_MS / 1000));
            case BUSY: return activity.getString(R.string.report_fail_busy);
            case CANCELLED: return activity.getString(R.string.report_cancelled);
            case REJECTED: return activity.getString(R.string.report_fail_rejected);
            default: return activity.getString(R.string.report_fail_server);
        }
    }

    private static String version(Activity activity) {
        try {
            String v = activity.getPackageManager().getPackageInfo(activity.getPackageName(), 0).versionName;
            return v == null ? "" : v;
        } catch (PackageManager.NameNotFoundException e) {
            return "";
        }
    }

    private static void openIssue(Activity activity, String code, String version) {
        Log.i("S2Arm", "故障报修：打开 GitHub 发帖页（短码 " + code + "）");
        try {
            activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(DiagReport.issueUrl(code, version))));
        } catch (ActivityNotFoundException e) {   // 没有浏览器：页面上已写着仓库地址，复制短码照样能手动发
            Log.w("S2Arm", "故障报修：没有能打开网页的应用", e);
        }
    }

    private static void copyCode(Activity activity, String code) {
        ClipboardManager clipboard = activity.getSystemService(ClipboardManager.class);
        if (clipboard != null) clipboard.setPrimaryClip(ClipData.newPlainText("S2Arm", code));   // Android 13 起系统自己弹「已复制」
        Log.i("S2Arm", "故障报修：短码已复制");
    }
}
