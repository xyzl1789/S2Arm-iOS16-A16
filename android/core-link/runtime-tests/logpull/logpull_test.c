// 游戏进程宿主日志直取口（android/native/logpull.c）宿主单测：真实生产实现 + 真实抽象套接字，只换允许的对端 uid 与套接字名。
//   期望值手写：从 0 拉回整份、从中间拉回尾巴、写入新行后从旧末尾拉回新增、坏请求 / 对端身份不符回 0 字节。
//   只能 Linux（抽象命名空间与 SO_PEERCRED）。
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include "../../../native/logpull.c"

static char g_name[64];
static int bad, n;
static void eq_str(const char *what, const char *want, const char *got) {
    n++;
    if (strcmp(want, got)) { printf("✗ %s：期望「%s」→ 真结果「%s」\n", what, want, got); bad++; }
}
static size_t ask(const char *req, char *out, size_t cap) {
    int c = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0); assert(c >= 0);
    struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX;
    size_t len = strlen(g_name); memcpy(a.sun_path + 1, g_name, len);
    assert(!connect(c, (struct sockaddr *)&a, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + len)));
    // 对端身份不符 / 坏请求时口读到就关：关得比这次写还早时写会撞上 EPIPE / ECONNRESET（不带 MSG_NOSIGNAL 就是 SIGPIPE，整个进程被杀、失败行没刷出来，
    //   run.py 的变异负对照因此偶发判成「没变红」）。这几项的期望本来就是读回 0 字节，写失败照常往下读
    ssize_t w = send(c, req, strlen(req), MSG_NOSIGNAL);
    assert(w == (ssize_t)strlen(req) || (w < 0 && (errno == EPIPE || errno == ECONNRESET)));
    size_t got = 0; ssize_t r;
    while (got < cap - 1 && (r = read(c, out + got, cap - 1 - got)) > 0) got += (size_t)r;
    out[got] = 0; close(c); return got;
}
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);   // 中途崩了已打的行也留得下（输出走管道，缺省整块缓冲）
    char path[] = "/tmp/s2a-logpull-XXXXXX";
    int wfd = mkstemp(path); assert(wfd >= 0);
    assert(write(wfd, "hello\nworld\n", 12) == 12);
    snprintf(g_name, sizeof g_name, "s2arm-log-test.%d", (int)getpid());
    s2a_logpull_name_override = g_name;
    s2a_logpull_peer_uid = getuid();
    g_s2a_logfd = open("/dev/null", O_WRONLY | O_CLOEXEC);   // 起口时打的「在听」行不进被测文件，期望字节才手写得出
    assert(s2a_android_logpull_start() == 0);
    g_s2a_logfd = wfd;   // 口按请求时的 g_s2a_logfd 读文件
    char out[256];
    ask("0\n", out, sizeof out);  eq_str("从 0 拉回整份", "hello\nworld\n", out);
    ask("6\n", out, sizeof out);  eq_str("从偏移 6 拉回尾巴", "world\n", out);
    assert(write(wfd, "more\n", 5) == 5);
    ask("12\n", out, sizeof out); eq_str("写入新行后从旧末尾拉回新增", "more\n", out);
    ask("99\n", out, sizeof out); eq_str("偏移超过末尾回 0 字节", "", out);
    ask("abc\n", out, sizeof out); eq_str("坏请求回 0 字节", "", out);
    s2a_logpull_peer_uid = getuid() + 1;
    ask("0\n", out, sizeof out);  eq_str("对端身份不符（不是允许的 uid）回 0 字节", "", out);
    unlink(path);
    if (bad) { printf("✗ logpull_test：%d/%d 项不符\n", bad, n); return 1; }
    printf("✓ logpull_test：%d 项全符\n", n);
    return 0;
}
