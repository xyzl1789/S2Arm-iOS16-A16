// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
package org.s2arm.android;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Pattern;

/**
 * "Report a problem": hands a diagnostic bundle (DiagnosticExport, the same redacted zip the export writes, with the
 * player's note in the manifest) to the upload service and returns its short code. Same protocol as iOS
 * (ios/diag_upload.h, ios/diag.m post_zip) and the desktop launchers (pack/jobs/diag_upload.py):
 * <ul>
 * <li>POST https://diag.s2arm.com/v1/upload, body = the zip as is; Content-Type: application/zip,
 *     X-S2Arm-Client: android/&lt;version&gt;; an explicit User-Agent (pack/jobs/diag_upload.py: the upload host's edge
 *     rejects some default library agents). Only this host: *.workers.dev is not reachable from mainland China.</li>
 * <li>200 {"code":"D-XXXX","expiresAt":…}; 400 / 413 {"error","message"} (message: one player-facing Chinese line);
 *     429 {"error":"rate_limited","retryAfter":…} (5 per source per 60 s).</li>
 * <li>Network error or 5xx: one retry after 2 s. 429, 400 / 413 and a 200 without a well-formed code fail at once
 *     (s2a_diag_up_verdict). 90 s in total for both attempts (DIAG_UPLOAD_TOTAL_S), then it is a timeout.</li>
 * </ul>
 * Pure Java (java.net, no android.*), so the host tests drive it against a local server. Nothing here logs; the
 * note never leaves the bundle.
 */
final class DiagReport {
    static final String ENDPOINT = "https://diag.s2arm.com/v1/upload";
    // 短码页「去 GitHub 发帖」：同 ios/diag_upload.h S2A_DIAG_ISSUE_*（模板 .github/ISSUE_TEMPLATE/问题回报.yml）
    static final String REPO = "github.com/jhaizhou-ops/S2Arm";
    static final String ISSUE_NEW = "https://github.com/jhaizhou-ops/S2Arm/issues/new";
    static final String ISSUE_TEMPLATE = "问题回报.yml";
    static final String ISSUE_TITLE = "[问题] ";
    static final long TOTAL_MS = 90_000;
    static final int REQUEST_TIMEOUT_MS = 30_000;
    static final long RETRY_WAIT_MS = 2_000;
    static final int MAX_REPLY_BYTES = 64 << 10;
    /** Input cap for the note field: the manifest (DiagnosticBundlePolicy.MAX_MANIFEST_BYTES) must still fit. */
    static final int MAX_NOTE_CHARS = 2000;
    // D- + 4 位，字符集 23456789ABCDEFGHJKMNPQRSTVWXYZ（去掉 0 1 I L O U），同 s2a_diag_code_ok
    private static final Pattern CODE = Pattern.compile("D-[23456789ABCDEFGHJKMNPQRSTVWXYZ]{4}");

    private DiagReport() {}

    /** The note is required (as iOS since 11-19): something other than white space. */
    static boolean noteOk(CharSequence note) {
        return note != null && !note.toString().strip().isEmpty();
    }

    static boolean codeOk(String code) {
        return code != null && CODE.matcher(code).matches();
    }

    enum Verdict { OK, RETRY, FAIL }

    /** Port of s2a_diag_up_verdict (ios/diag_upload.h). status 0 = no response; attempt counts from 0. */
    static Verdict verdict(int status, boolean netError, int attempt, String code) {
        if (!netError && status == 200) return codeOk(code) ? Verdict.OK : Verdict.FAIL;
        if (attempt == 0 && (netError || status >= 500)) return Verdict.RETRY;
        return Verdict.FAIL;
    }

    /** What the page tells the player; each failure has its own sentence (ios/diag.m post_zip). */
    enum Kind { OK, NETWORK, TIMEOUT, BUSY, REJECTED, SERVER, CANCELLED }

    static final class Outcome {
        final Kind kind;
        final String code;      // OK only
        final int status;       // last HTTP status, 0 = none
        final String error;     // server "error" (REJECTED / BUSY), "" if none
        final String message;   // server "message" (player-facing Chinese line), "" if none
        final String detail;    // NETWORK: the exception, for the sentence and the log
        final int attempts;
        Outcome(Kind kind, String code, int status, String error, String message, String detail, int attempts) {
            this.kind = kind;
            this.code = code;
            this.status = status;
            this.error = error == null ? "" : error;
            this.message = message == null ? "" : message;
            this.detail = detail == null ? "" : detail;
            this.attempts = attempts;
        }
    }

    /** X-S2Arm-Client: android/&lt;version&gt; (the service records it, never decides on it). */
    static String clientTag(String version) {
        String v = version == null ? "" : version.replaceAll("[^0-9A-Za-z.+_-]", "");
        if (v.length() > 40) v = v.substring(0, 40);
        return "android/" + (v.isEmpty() ? "-" : v);
    }

    /**
     * The issue form prefilled with the code (ios/diag.m issue_url): template, logs = code, version, title.
     * No platform: the form's dropdown has no Android option yet, and GitHub only preselects an exact option.
     */
    static String issueUrl(String code, String version) {
        StringBuilder u = new StringBuilder(ISSUE_NEW).append("?template=").append(encode(ISSUE_TEMPLATE))
            .append("&logs=").append(encode(code));
        if (version != null && !version.isEmpty()) u.append("&version=").append(encode(version));
        return u.append("&title=").append(encode(ISSUE_TITLE)).toString();
    }

    /** URL query value: letters, digits and -._~ stay, every other UTF-8 byte is %XX (no '+' for space). */
    static String encode(String value) {
        StringBuilder out = new StringBuilder();
        for (byte b : value.getBytes(StandardCharsets.UTF_8)) {
            int c = b & 0xff;
            if (c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '-' || c == '.' || c == '_' || c == '~')
                out.append((char) c);
            else out.append(String.format(Locale.ROOT, "%%%02X", c));
        }
        return out.toString();
    }

    /** A string field of the JSON reply, or null (no body, not JSON, not an object, not a string). */
    static String field(String body, String key) {
        if (body == null || body.isEmpty()) return null;
        try {
            Object value = Json.parse(body);
            Object v = value instanceof Map ? ((Map<?, ?>) value).get(key) : null;
            return v instanceof String ? (String) v : null;
        } catch (RuntimeException e) {
            return null;
        }
    }

    /** One upload in flight; cancel() from any thread stops it (the outcome is CANCELLED, no retry). */
    static final class Upload {
        private volatile boolean cancelled;
        private volatile HttpURLConnection current;
        void cancel() {
            cancelled = true;
            HttpURLConnection c = current;
            if (c != null) c.disconnect();
            synchronized (this) { notifyAll(); }
        }
        boolean cancelled() { return cancelled; }
    }

    /** Uploads the bundle: at most two attempts within totalMs. Blocks; call off the main thread. */
    static Outcome send(String url, Path zip, String client, long totalMs, long retryWaitMs, Upload upload) {
        long deadline = System.nanoTime() + totalMs * 1_000_000L;
        for (int attempt = 0; ; attempt++) {
            if (upload.cancelled()) return new Outcome(Kind.CANCELLED, null, 0, null, null, null, attempt);
            long left = (deadline - System.nanoTime()) / 1_000_000L;
            if (left < 1000) return new Outcome(Kind.TIMEOUT, null, 0, null, null, null, attempt);
            Reply r = post(url, zip, client, deadline, upload);
            if (upload.cancelled()) return new Outcome(Kind.CANCELLED, null, r.status, null, null, null, attempt + 1);
            if (r.failure != null && (r.timedOut || deadline - System.nanoTime() < 1_000_000_000L))
                return new Outcome(Kind.TIMEOUT, null, r.status, null, null, describe(r.failure), attempt + 1);
            String code = r.failure == null && r.status == 200 ? field(r.body, "code") : null;
            Verdict v = verdict(r.status, r.failure != null, attempt, code);
            if (v == Verdict.OK) return new Outcome(Kind.OK, code, r.status, null, null, null, attempt + 1);
            if (v == Verdict.RETRY) {
                long wait = Math.min(retryWaitMs, Math.max(0, (deadline - System.nanoTime()) / 1_000_000L));
                synchronized (upload) {
                    long end = System.nanoTime() + wait * 1_000_000L;
                    for (long ms = wait; ms > 0 && !upload.cancelled(); ms = (end - System.nanoTime()) / 1_000_000L) {
                        try { upload.wait(ms); }
                        catch (InterruptedException e) { Thread.currentThread().interrupt(); upload.cancel(); }
                    }
                }
                continue;
            }
            String error = field(r.body, "error"), message = field(r.body, "message");
            Kind kind = r.failure != null ? Kind.NETWORK
                : r.status == 429 ? Kind.BUSY
                : r.status == 400 || r.status == 413 ? Kind.REJECTED
                : Kind.SERVER;   // 5xx twice, other statuses, or a 200 without a well-formed code (iOS: same sentence)
            return new Outcome(kind, null, r.status, error, message == null ? null : message.strip(),
                               r.failure == null ? null : describe(r.failure), attempt + 1);
        }
    }

    static Outcome send(Path zip, String client, Upload upload) {
        return send(ENDPOINT, zip, client, TOTAL_MS, RETRY_WAIT_MS, upload);
    }

    private static String describe(IOException e) {
        String m = e.getMessage();
        return e.getClass().getSimpleName() + (m == null || m.isEmpty() ? "" : ": " + m);
    }

    private static final class Reply {
        int status;
        String body = "";
        IOException failure;
        boolean timedOut;
    }

    /** One POST. Never throws: a transport failure comes back in Reply.failure. */
    private static Reply post(String url, Path zip, String client, long deadline, Upload upload) {
        Reply r = new Reply();
        HttpURLConnection c = null;
        Thread watchdog = null;
        try {
            long size = Files.size(zip), leftMs = Math.max(1, (deadline - System.nanoTime()) / 1_000_000L);
            c = (HttpURLConnection) java.net.URI.create(url).toURL().openConnection();
            final HttpURLConnection conn = c;
            upload.current = c;
            if (upload.cancelled()) throw new IOException("cancelled");
            int per = (int) Math.max(1, Math.min(REQUEST_TIMEOUT_MS, leftMs));
            c.setConnectTimeout(per);
            c.setReadTimeout(per);
            c.setRequestMethod("POST");
            c.setDoOutput(true);
            c.setUseCaches(false);
            c.setInstanceFollowRedirects(false);
            c.setFixedLengthStreamingMode(size);
            c.setRequestProperty("Content-Type", "application/zip");
            c.setRequestProperty("X-S2Arm-Client", client);
            c.setRequestProperty("User-Agent", "S2Arm/" + client);
            // Total limit: the per-read timeout alone lets a trickling reply run on, so the copy loops check the deadline
            // between chunks; a connect or write that blocks outright is cut by disconnecting at the deadline.
            watchdog = new Thread(() -> {
                try {
                    Thread.sleep(leftMs);
                    r.timedOut = true;
                    conn.disconnect();
                } catch (InterruptedException ignored) { }
            }, "s2a-diag-upload-deadline");
            watchdog.setDaemon(true);
            watchdog.start();
            try (InputStream in = Files.newInputStream(zip, StandardOpenOption.READ, LinkOption.NOFOLLOW_LINKS);
                 OutputStream out = c.getOutputStream()) {
                byte[] buffer = new byte[64 << 10];
                for (int n; (n = in.read(buffer)) > 0; ) {
                    if (upload.cancelled()) throw new IOException("cancelled");
                    if (System.nanoTime() >= deadline) { r.timedOut = true; throw new IOException("total time limit"); }
                    out.write(buffer, 0, n);
                }
            }
            r.status = c.getResponseCode();
            InputStream body = r.status >= 400 ? c.getErrorStream() : c.getInputStream();
            if (body != null) try (InputStream b = body) { r.body = readCapped(b, deadline, r, upload); }
        } catch (IOException e) {
            r.failure = e;
        } finally {
            if (watchdog != null) watchdog.interrupt();
            upload.current = null;
            if (c != null) c.disconnect();
        }
        return r;
    }

    private static String readCapped(InputStream in, long deadline, Reply r, Upload upload) throws IOException {
        byte[] buf = new byte[MAX_REPLY_BYTES];
        int len = 0;
        for (int n; len < buf.length && (n = in.read(buf, len, buf.length - len)) > 0; ) {
            len += n;
            if (upload.cancelled()) throw new IOException("cancelled");
            if (System.nanoTime() >= deadline) { r.timedOut = true; throw new IOException("total time limit"); }
        }
        return new String(buf, 0, len, StandardCharsets.UTF_8);
    }
}
