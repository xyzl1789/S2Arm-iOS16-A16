// 游戏进程宿主日志直取（不经 logcat）。
//   有的机型 logd 对应用日志限速，整局把游戏进程的行全吞掉（12-02：一台手机上 0100F2C0115B6000 首次起局 15 分钟，logcat 里本进程 0 行），
//   测量 / 诊断看不到加载进度。宿主日志本来就整份落在应用私有目录（os.c s2a_android_session_log_start），这里给它开一个只读口：
//   本机抽象套接字 "s2arm-log.<进程名>"（进程名取 /proc/self/cmdline，即「<游戏包名>:game」），
//   只认 adb shell（uid 2000）对端——别的 App 连进来直接断开（同导入直传 LibraryActivity.receiveImport 的规矩）。
//   一次连接一问一答：对端写一行十进制偏移，回日志文件 [偏移, 当前末尾) 的字节，然后断开。不碰写日志的路径，游戏线程零开销。
//   取用：android/tools/game_log_pull.py（adb forward tcp:0 localabstract:s2arm-log.<进程名>，按偏移增量拉）。
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "../../runtime/src/native.h"   // g_s2a_logfd

#define S2A_LOGPULL_PREFIX "s2arm-log."
#ifdef S2A_UNIT_TEST
unsigned s2a_logpull_peer_uid = 2000;     // 单测把允许的对端 uid 换成自己
const char *s2a_logpull_name_override;    // 单测换套接字名（同机并行跑不撞名）
#else
static const unsigned s2a_logpull_peer_uid = 2000;   // AID_SHELL
#endif

static int logpull_name(char *out, size_t cap) {
#ifdef S2A_UNIT_TEST
    if (s2a_logpull_name_override) return snprintf(out, cap, "%s", s2a_logpull_name_override) < (int)cap ? 0 : -1;
#endif
    char cmd[200] = {0};
    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, cmd, sizeof cmd - 1);
    close(fd);
    if (n <= 0 || !cmd[0]) return -1;
    return snprintf(out, cap, S2A_LOGPULL_PREFIX "%s", cmd) < (int)cap ? 0 : -1;
}

static void serve_one(int c) {
    struct ucred cr; socklen_t cl = sizeof cr;
    if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cr, &cl) || cr.uid != s2a_logpull_peer_uid) return;
    struct timeval tv = {5, 0};
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    char line[32]; size_t got = 0;
    while (got < sizeof line - 1) {
        ssize_t r = recv(c, line + got, 1, 0);
        if (r <= 0) return;
        if (line[got] == '\n') break;
        got++;
    }
    line[got] = 0;
    char *end = NULL; errno = 0;
    unsigned long long off = strtoull(line, &end, 10);
    if (errno || end == line || *end) return;
    char path[64]; snprintf(path, sizeof path, "/proc/self/fd/%d", g_s2a_logfd);
    int fd = open(path, O_RDONLY | O_CLOEXEC);   // 另开读描述：不动原生写描述的偏移
    if (fd < 0) return;
    char buf[64 << 10];
    for (;;) {
        ssize_t r = pread(fd, buf, sizeof buf, (off_t)off);
        if (r <= 0) break;
        for (ssize_t sent = 0; sent < r;) {
            ssize_t w = send(c, buf + sent, (size_t)(r - sent), MSG_NOSIGNAL);
            if (w <= 0) { close(fd); return; }
            sent += w;
        }
        off += (unsigned long long)r;
    }
    close(fd);
}

static void *logpull_main(void *arg) {
    int srv = (int)(intptr_t)arg;
    for (;;) {
        int c = accept4(srv, NULL, NULL, SOCK_CLOEXEC);
        if (c < 0) { if (errno == EINTR || errno == ECONNABORTED) continue; break; }
        serve_one(c);
        close(c);
    }
    close(srv);
    return NULL;
}

// 会话日志绑好后调一次（os.c）；起不来只打一行，不影响起局。回 0 = 在听
int s2a_android_logpull_start(void) {
    static atomic_int started;
    int expected = 0;
    if (!atomic_compare_exchange_strong(&started, &expected, 1)) return 0;
    struct sockaddr_un a; memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    char name[sizeof a.sun_path - 1];
    if (logpull_name(name, sizeof name)) { LOG("日志直取：取不到进程名，不开（只影响测量取日志）"); return -1; }
    size_t len = strlen(name);
    memcpy(a.sun_path + 1, name, len);   // 抽象命名空间：首字节 0，不落文件
    int srv = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (srv < 0) { LOG("日志直取：建套接字失败 errno=%d（只影响测量取日志）", errno); return -1; }
    if (bind(srv, (struct sockaddr *)&a, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + len)) || listen(srv, 2)) {
        LOG("日志直取：%s 监听失败 errno=%d（只影响测量取日志）", name, errno); close(srv); return -1;
    }
    pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 128 << 10);
    int e = pthread_create(&t, &at, logpull_main, (void *)(intptr_t)srv);
    pthread_attr_destroy(&at);
    if (e) { LOG("日志直取：起线程失败 %d（只影响测量取日志）", e); close(srv); return -1; }
    LOG("日志直取：在听 %s（只认 adb shell 对端；android/tools/game_log_pull.py 取）", name);
    return 0;
}
