// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
package org.s2arm.android;

import com.sun.net.httpserver.HttpServer;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.TimeZone;
import java.util.TreeMap;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * 故障报修（DiagReport）的宿主单测：必填、短码格式、结果判断（照 ios/diag_upload.h s2a_diag_up_verdict 手写的表）、
 * 请求构造（本机 127.0.0.1 假服务器收下的方法 / 路径 / 头 / 正文）、失败分类与重试次数、总时限、取消、发帖链接（期望用 Python
 * urllib.parse.quote 另算后抄进来），以及打包：玩家的一句写进 manifest 顶层 note 并经脱敏。不连外网。
 * 参数：args[0] = 写出的带 note 诊断包放哪（run.sh 再拿收件契约 tools/diag_contract/diag_contract.py 判一遍收不收）。
 */
public final class DiagReportTest {
    private static int checks, fails;

    private static void expect(String what, Object want, Object got) {
        checks++;
        if (want == null ? got != null : !want.equals(got)) {
            fails++;
            System.err.println("【红】" + what + "：期望 " + want + "，实得 " + got);
        }
    }

    /** 假服务器的一次回应：状态、正文、回应前停多久。 */
    private static final class Step {
        final int status; final String body; final long delayMs;
        Step(int status, String body, long delayMs) { this.status = status; this.body = body; this.delayMs = delayMs; }
    }

    private static final class Seen {
        String method, path, contentType, client, agent; byte[] body;
    }

    private static final class Fake implements AutoCloseable {
        final HttpServer server;
        final ConcurrentLinkedQueue<Seen> seen = new ConcurrentLinkedQueue<>();
        final java.util.concurrent.atomic.AtomicInteger replied = new java.util.concurrent.atomic.AtomicInteger();   // 压完延时、开始回应的次数
        final List<Step> steps;
        Fake(Step... steps) throws IOException {
            this.steps = new ArrayList<>(Arrays.asList(steps));
            server = HttpServer.create(new InetSocketAddress(InetAddress.getLoopbackAddress(), 0), 0);
            server.createContext("/", ex -> {
                Seen s = new Seen();
                s.method = ex.getRequestMethod();
                s.path = ex.getRequestURI().getPath();
                s.contentType = ex.getRequestHeaders().getFirst("Content-Type");
                s.client = ex.getRequestHeaders().getFirst("X-S2Arm-Client");
                s.agent = ex.getRequestHeaders().getFirst("User-Agent");
                try (InputStream in = ex.getRequestBody()) { s.body = in.readAllBytes(); }
                seen.add(s);
                Step step;
                synchronized (this.steps) { step = this.steps.size() > 1 ? this.steps.remove(0) : this.steps.get(0); }
                try { Thread.sleep(Math.max(0, step.delayMs)); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
                replied.incrementAndGet();
                byte[] out = step.body.getBytes(StandardCharsets.UTF_8);
                try {
                    if (step.delayMs < 0) {   // 滴灌：回 200 头后每 -delayMs 毫秒给一个字节，每次读都不超时，只有总时限能截住
                        ex.sendResponseHeaders(200, 30);
                        try (OutputStream o = ex.getResponseBody()) {
                            for (int i = 0; i < 30; i++) { o.write(' '); o.flush(); Thread.sleep(-step.delayMs); }
                        } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
                        return;
                    }
                    ex.getResponseHeaders().set("Content-Type", "application/json");
                    if (step.status == 302) ex.getResponseHeaders().set("Location", url() + "/elsewhere");
                    ex.sendResponseHeaders(step.status, out.length == 0 ? -1 : out.length);
                    if (out.length > 0) try (OutputStream o = ex.getResponseBody()) { o.write(out); }
                } catch (IOException ignored) {   // 客户端已断开（超时 / 取消）
                } finally { ex.close(); }
            });
            server.setExecutor(java.util.concurrent.Executors.newCachedThreadPool(r -> { Thread t = new Thread(r); t.setDaemon(true); return t; }));
            server.start();
        }
        String url() { return "http://127.0.0.1:" + server.getAddress().getPort(); }
        String upload() { return url() + "/v1/upload"; }
        @Override public void close() { server.stop(0); }
    }

    private static DiagReport.Outcome send(String url, Path zip, long totalMs, long retryMs) {
        return DiagReport.send(url, zip, "android/0.7.0", totalMs, retryMs, new DiagReport.Upload());
    }

    public static void main(String[] args) throws Exception {
        Path root = Files.createTempDirectory("s2a-diag-report-");
        try {
            run(root, Path.of(args[0]));
        } finally {
            try (java.util.stream.Stream<Path> all = Files.walk(root)) {
                all.sorted(Collections.reverseOrder()).forEach(p -> { try { Files.delete(p); } catch (IOException ignored) { } });
            }
        }
        System.out.println("DiagReport：" + checks + " 项检查，" + fails + " 项红");
        if (fails != 0) System.exit(1);
    }

    private static void run(Path root, Path bundleOut) throws Exception {
        // ---- 1. 必填：空 / 只有空白（含全角空格、换行）不算写了
        expect("必填：null", false, DiagReport.noteOk(null));
        expect("必填：空串", false, DiagReport.noteOk(""));
        expect("必填：只有空白", false, DiagReport.noteOk(" \t\n　 "));
        expect("必填：一个字", true, DiagReport.noteOk("黑"));
        expect("必填：前后空白里有字", true, DiagReport.noteOk("  画面全黑 \n"));

        // ---- 2. 短码：D- + 4 位，字符集 23456789ABCDEFGHJKMNPQRSTVWXYZ（ios/diag_upload.h s2a_diag_code_ok）
        for (String ok : new String[] {"D-7K3Q", "D-2222", "D-ZZZZ", "D-CJSN"}) expect("短码合格：" + ok, true, DiagReport.codeOk(ok));
        for (String bad : new String[] {null, "", "D-7K3", "D-7K3QX", "d-7k3q", "D-7K3O", "D-0000", "D-1ABC", "D-IABC", "D-LABC", "D-UABC",
                                        "X-7K3Q", "D_7K3Q", " D-7K3Q", "D-7K3Q\n"})
            expect("短码不合格：" + bad, false, DiagReport.codeOk(bad));

        // ---- 3. 结果判断（s2a_diag_up_verdict 逐条手写）
        Object[][] table = {
            {200, false, 0, "D-7K3Q", DiagReport.Verdict.OK}, {200, false, 1, "D-7K3Q", DiagReport.Verdict.OK},
            {200, false, 0, "D-7K3O", DiagReport.Verdict.FAIL}, {200, false, 0, null, DiagReport.Verdict.FAIL},
            {0, true, 0, null, DiagReport.Verdict.RETRY}, {0, true, 1, null, DiagReport.Verdict.FAIL},
            {500, false, 0, null, DiagReport.Verdict.RETRY}, {503, false, 0, null, DiagReport.Verdict.RETRY}, {503, false, 1, null, DiagReport.Verdict.FAIL},
            {429, false, 0, null, DiagReport.Verdict.FAIL}, {400, false, 0, null, DiagReport.Verdict.FAIL}, {413, false, 0, null, DiagReport.Verdict.FAIL},
            {302, false, 0, null, DiagReport.Verdict.FAIL}, {200, true, 0, "D-7K3Q", DiagReport.Verdict.RETRY},
        };
        for (Object[] t : table)
            expect("判断 " + Arrays.toString(t), t[4], DiagReport.verdict((Integer) t[0], (Boolean) t[1], (Integer) t[2], (String) t[3]));

        // ---- 4. 头与发帖链接
        expect("来源头", "android/0.7.0", DiagReport.clientTag("0.7.0"));
        expect("来源头：去掉怪字符", "android/0.7.0-beta+abcx", DiagReport.clientTag("0.7.0-beta+abc (x)"));
        expect("来源头：没版本", "android/-", DiagReport.clientTag(null));
        expect("发帖链接",
            "https://github.com/jhaizhou-ops/S2Arm/issues/new?template=%E9%97%AE%E9%A2%98%E5%9B%9E%E6%8A%A5.yml&logs=D-7K3Q&version=0.7.0%20beta&title=%5B%E9%97%AE%E9%A2%98%5D%20",
            DiagReport.issueUrl("D-7K3Q", "0.7.0 beta"));
        expect("发帖链接：没版本就不带 version",
            "https://github.com/jhaizhou-ops/S2Arm/issues/new?template=%E9%97%AE%E9%A2%98%E5%9B%9E%E6%8A%A5.yml&logs=D-7K3Q&title=%5B%E9%97%AE%E9%A2%98%5D%20",
            DiagReport.issueUrl("D-7K3Q", ""));
        expect("回应解析：code", "D-7K3Q", DiagReport.field("{\"code\":\"D-7K3Q\",\"expiresAt\":1767225600000}", "code"));
        expect("回应解析：不是 JSON", null, DiagReport.field("<html>502</html>", "code"));
        expect("回应解析：code 不是字符串", null, DiagReport.field("{\"code\":7}", "code"));
        expect("回应解析：数组", null, DiagReport.field("[\"D-7K3Q\"]", "code"));

        // ---- 5. 打包：玩家那一句进 manifest 顶层 note，经脱敏；包本身照常（run.sh 再过收件契约）
        Path saves = root.resolve("files/user/0/saves");
        Path state = saves.resolve("0100000000010000/ryujinx-android");
        Files.createDirectories(state);
        Files.write(state.resolve("host-1-100-aaaaaa.log"), "frame 1\n".getBytes(StandardCharsets.UTF_8));
        List<String[]> prefixes = new ArrayList<>();
        prefixes.add(new String[] {"/data/user/0/org.s2arm.android", "<APP>"});
        DiagnosticRedactor redactor = new DiagnosticRedactor(prefixes, DiagnosticRedactor.keyValues(""));
        Map<String, Map<String, String>> info = new TreeMap<>();
        info.put("app", new TreeMap<>(Map.of("package", "org.s2arm.android", "version", "0.7.0")));
        String note = "进第二关后画面全黑 \"引号\"\n联系 synth@example.invalid";
        Path out = root.resolve("cache/diag");
        DiagnosticBundleWriter.Result r = DiagnosticBundleWriter.write(saves, null, out, redactor::redact, info, new ArrayList<>(), "diag",
            1_794_450_225_000L, TimeZone.getTimeZone("UTC"), DiagnosticBundleWriter.MAX_ZIP_BYTES, note);
        Map<String, byte[]> entries = unzip(r.bundle);
        Object manifest = Json.parse(new String(entries.get("manifest.json"), StandardCharsets.UTF_8));
        expect("manifest.note = 脱敏后的那一句", "进第二关后画面全黑 \"引号\"\n联系 [EMAIL]", ((Map<?, ?>) manifest).get("note"));
        expect("manifest.schema", 1L, ((Number) ((Map<?, ?>) manifest).get("schema")).longValue());
        expect("包内条目", Arrays.asList("manifest.json", "logs/host.log"), new ArrayList<>(entries.keySet()));
        Files.createDirectories(bundleOut.toAbsolutePath().getParent());
        Files.copy(r.bundle, bundleOut, java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        byte[] zipBytes = Files.readAllBytes(r.bundle);

        // ---- 6. 请求构造：POST /v1/upload，正文就是包的字节，头三项
        try (Fake f = new Fake(new Step(200, "{\"code\":\"D-7K3Q\",\"expiresAt\":1767225600000}", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("成功：结果", DiagReport.Kind.OK, o.kind);
            expect("成功：短码", "D-7K3Q", o.code);
            expect("成功：只传一次", 1, f.seen.size());
            Seen s = f.seen.peek();
            expect("方法", "POST", s.method);
            expect("路径", "/v1/upload", s.path);
            expect("Content-Type", "application/zip", s.contentType);
            expect("X-S2Arm-Client", "android/0.7.0", s.client);
            expect("User-Agent", "S2Arm/android/0.7.0", s.agent);
            expect("正文 = 包原样", true, Arrays.equals(zipBytes, s.body));
        }
        // ---- 7. 失败分类与重试：网络 / 5xx 重试一次；429、400 / 413、200 但码不对不重试
        try (Fake f = new Fake(new Step(503, "", 0), new Step(200, "{\"code\":\"D-CJSN\"}", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("5xx 后重试成功", DiagReport.Kind.OK + "/D-CJSN/2/2", o.kind + "/" + o.code + "/" + o.attempts + "/" + f.seen.size());
        }
        try (Fake f = new Fake(new Step(502, "", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("两次 5xx", DiagReport.Kind.SERVER + "/502/2", o.kind + "/" + o.status + "/" + f.seen.size());
        }
        try (Fake f = new Fake(new Step(429, "{\"error\":\"rate_limited\",\"retryAfter\":60}", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("429 不重试", DiagReport.Kind.BUSY + "/rate_limited/1", o.kind + "/" + o.error + "/" + f.seen.size());
        }
        try (Fake f = new Fake(new Step(413, "{\"error\":\"too_large\",\"message\":\"诊断包超过 30 MB。\"}", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("413 被拒带原因", DiagReport.Kind.REJECTED + "/too_large/诊断包超过 30 MB。/1", o.kind + "/" + o.error + "/" + o.message + "/" + f.seen.size());
        }
        try (Fake f = new Fake(new Step(400, "{\"error\":\"forbidden_file\",\"message\":\"诊断包里有不收的文件类型：x.bin\"}", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("400 被拒", DiagReport.Kind.REJECTED + "/forbidden_file/1", o.kind + "/" + o.error + "/" + f.seen.size());
        }
        try (Fake f = new Fake(new Step(200, "{\"code\":\"D-0OIL\"}", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("200 但短码不合格式：失败、不给玩家对不上的码", DiagReport.Kind.SERVER + "/null/1", o.kind + "/" + o.code + "/" + f.seen.size());
        }
        try (Fake f = new Fake(new Step(200, "<html>ok</html>", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("200 但回应不是 JSON", DiagReport.Kind.SERVER, o.kind);
        }
        try (Fake f = new Fake(new Step(302, "", 0))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 10_000, 50);
            expect("302 不跟跳转", DiagReport.Kind.SERVER + "/302/1", o.kind + "/" + o.status + "/" + f.seen.size());
        }
        String closed;
        try (Fake f = new Fake(new Step(200, "", 0))) { closed = f.upload(); }
        DiagReport.Outcome net = send(closed, r.bundle, 10_000, 50);
        expect("连不上：网络失败、试了两次", DiagReport.Kind.NETWORK + "/2", net.kind + "/" + net.attempts);
        expect("连不上：带原因", true, !net.detail.isEmpty());
        // ---- 8. 总时限：服务器一直不回，到点按超时（不是网络失败）。不卡「1.5 秒 + 容差」的墙钟（原判 3 秒内停，进程被停顿两秒就假红）：
        //   服务器压 60 秒才回（长过每次读的 30 秒超时），总时限截住时客户端在每次读超时（REQUEST_TIMEOUT_MS）之前就停、服务器还没回；
        //   总时限没截住则要等到 30 秒读超时或 60 秒的回应。滴灌那条：9 秒才回完、回的不是 JSON，总时限不截就到不了「超时」
        try (Fake f = new Fake(new Step(200, "{\"code\":\"D-7K3Q\"}", 60_000))) {
            long t0 = System.nanoTime();
            DiagReport.Outcome o = send(f.upload(), r.bundle, 1_500, 50);
            long ms = (System.nanoTime() - t0) / 1_000_000;
            expect("总时限：超时", DiagReport.Kind.TIMEOUT, o.kind);
            expect("总时限：比每次读的超时（" + DiagReport.REQUEST_TIMEOUT_MS + " 毫秒）先停、没等服务器回", true, ms < DiagReport.REQUEST_TIMEOUT_MS && f.replied.get() == 0);
        }
        try (Fake f = new Fake(new Step(200, "", -300))) {
            DiagReport.Outcome o = send(f.upload(), r.bundle, 1_500, 50);
            expect("总时限：回应滴灌（每次读都不超时）也按超时停", DiagReport.Kind.TIMEOUT, o.kind);
        }
        // ---- 9. 取消：传着时取消、重试等待里取消，都立刻按「已取消」收尾、不再试
        try (Fake f = new Fake(new Step(200, "{\"code\":\"D-7K3Q\"}", 8_000))) {
            DiagReport.Upload u = new DiagReport.Upload();
            new Thread(() -> { try { Thread.sleep(300); } catch (InterruptedException ignored) { } u.cancel(); }).start();
            long t0 = System.nanoTime();
            DiagReport.Outcome o = DiagReport.send(f.upload(), r.bundle, "android/0.7.0", 20_000, 50, u);
            expect("传着时取消", DiagReport.Kind.CANCELLED + "/fast", o.kind + "/" + ((System.nanoTime() - t0) / 1_000_000 < 3_000 ? "fast" : "slow"));
        }
        try (Fake f = new Fake(new Step(500, "", 0))) {
            DiagReport.Upload u = new DiagReport.Upload();
            new Thread(() -> { try { Thread.sleep(300); } catch (InterruptedException ignored) { } u.cancel(); }).start();
            long t0 = System.nanoTime();
            DiagReport.Outcome o = DiagReport.send(f.upload(), r.bundle, "android/0.7.0", 20_000, 10_000, u);
            expect("重试等待里取消", DiagReport.Kind.CANCELLED + "/1/fast", o.kind + "/" + f.seen.size() + "/"
                + ((System.nanoTime() - t0) / 1_000_000 < 3_000 ? "fast" : "slow"));
        }
    }

    private static Map<String, byte[]> unzip(Path zip) throws IOException {
        Map<String, byte[]> out = new java.util.LinkedHashMap<>();
        try (ZipInputStream z = new ZipInputStream(Files.newInputStream(zip), StandardCharsets.UTF_8)) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                ByteArrayOutputStream b = new ByteArrayOutputStream();
                z.transferTo(b);
                out.put(e.getName(), b.toByteArray());
            }
        }
        return out;
    }
}
