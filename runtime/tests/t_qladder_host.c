// 档位梯子宿主单测（runtime/src/qladder_host.c）。期望手算：
//   帧率归游戏的款（没有 60 帧补丁 / 60 帧没开）梯子不跑、不压帧；60 帧靠补丁的款每局从 60 帧起（放开 = s2a_fps_hold(0)），
//   旧版留下的 ladder.txt（哪怕记着底档）不读也不写（#1688：一局掉帧之后每局都压在 30 帧）；
//   局内一直慢、有 GPU 读数 → 压回 30 帧（hold 1）并告诉玩家一次（原因 4）；没有 GPU 读数 → 不降；
//   玩家点「再试 60 帧」（s2a_ql_retry60）→ 下一帧放开（hold 0），不再弹「已恢复」；梯子从头到尾不改运行模式（S2A_DOCKED 原样、不调 s2a_console_mode_set）。
//   #48 P8：GPU 读数起局后才到（逐帧 GPU 时间晚 8 帧入账，之前 s2a_gpu_busy_ms 报 -1）→ 到之前不判，到了照判；
//   「这一局没有 GPU 读数」那一行要 10 秒还没有读数才打，起局头几帧的 -1 不打；
//   反证：修前安卓的口径（没有读数却报 GPU 忙恒为 0）→ 局内一直慢就压回 30 帧（读数方把 0 当成 GPU 忙 0%）。
#include "native.h"
#include "s2a_qladder.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
static int g_fps, g_hold = -1, g_mode_sets, g_notes, g_gpu_on;   // g_hold：最后一次 s2a_fps_hold（-1 没调）；g_notes：s2a_ios_fps_capped(4) 次数
static double g_gpu, g_gpu_step = 90;   // 每帧 GPU 忙累计加多少毫秒（修前安卓口径给 0：读数恒为 0）
static uint64_t g_now, g_gpu_from;      // 当前帧时刻；GPU 读数从这一刻起才有（之前 -1）
int s2a_fps_real_source(void) { return g_fps; } int s2a_fps_enabled(void) { return g_fps; } void s2a_fps_hold(int hold) { g_hold = hold; }
int s2a_widen_game(void) { return 0; } void s2a_console_mode_set(int docked) { (void)docked; g_mode_sets++; } int s2a_console_mode(void) { return -1; }
void s2a_ios_fps_capped(int reason) { g_notes += reason == 4 ? 1 : 100; }   // 「已恢复」（0）记 100，一眼看出不该弹的弹了
double s2a_gpu_busy_ms(void) { return g_gpu_on && g_now >= g_gpu_from ? g_gpu : -1; }
void s2a_ql_host_frame(uint64_t now, int game, uint64_t dt, int game_itv); void s2a_ql_retry60(void);
static int bad;
// 一种情况一个子进程（梯子状态是进程内静态）：fps = 60 帧靠补丁与否；ladder = 旧版 ladder.txt 内容（NULL 没有）；
//   gpu：0 没有 GPU 读数（一直 -1）、1 从第一帧起就有、2 起局 0.5 秒后才有（读数晚 8 帧入账）、3 修前安卓口径（没有读数却恒报 0）；
//   slow_s：局内慢帧（10 帧/秒、GPU 忙 90%）喂几秒；retry：之后点「再试 60 帧」再喂一帧。
//   输出「压帧 弹提示 切模式次数 S2A_DOCKED ladder.txt 没有读数行数」（最后一项：日志里「这一局没有 GPU 读数」那一行打了几次）
static void one(const char *why, int fps, const char *ladder, int gpu, int slow_s, int retry, const char *want) {
    char dir[] = "/tmp/t_qladder_host.XXXXXX"; if (!mkdtemp(dir)) { printf("✗ 建临时目录失败\n"); bad++; return; }
    char p[600]; snprintf(p, sizeof p, "%s/ladder.txt", dir);
    if (ladder) { FILE *f = fopen(p, "w"); fputs(ladder, f); fclose(f); }
    int fd[2]; if (pipe(fd)) { bad++; return; }
    pid_t pid = fork();
    if (!pid) { close(fd[0]); setenv("S2A_DOCS", dir, 1); unsetenv("S2A_AUTOPLAY"); unsetenv("S2A_LADDER"); setenv("S2A_DOCKED", "0", 1);
        FILE *lg = tmpfile(); if (lg) dup2(fileno(lg), 2);   // LOG 写 fd 2：截下来数「没有 GPU 读数」那一行
        g_fps = fps; g_gpu_on = gpu != 0; if (gpu == 3) g_gpu_step = 0;
        uint64_t now = 1000000000ull; g_gpu_from = gpu == 2 ? now + 500000000ull : 0; g_now = now; s2a_ql_host_frame(now, 0, 16666667ull, 1);
        for (int i = 0; i < slow_s * 10; i++) { now += 100000000ull; g_now = now; g_gpu += g_gpu_step; s2a_ql_host_frame(now, 1, 100000000ull, 1); }
        if (retry) { s2a_ql_retry60(); now += 16666667ull; g_now = now; s2a_ql_host_frame(now, 1, 16666667ull, 1); }
        FILE *f = fopen(p, "r"); char lt[32] = "-"; if (f) { if (!fgets(lt, sizeof lt, f)) lt[0] = 0; fclose(f); lt[strcspn(lt, "\n")] = 0; }
        int nogpu = 0; if (lg) { char ln[512]; rewind(lg); while (fgets(ln, sizeof ln, lg)) nogpu += strstr(ln, "没有 GPU 读数") != NULL; }
        const char *d = getenv("S2A_DOCKED"); char out[112]; snprintf(out, sizeof out, "%d %d %d %s %s %d", g_hold, g_notes, g_mode_sets, d ? d : "-", lt, nogpu);
        write(fd[1], out, strlen(out)); _exit(0); }
    close(fd[1]); char got[112] = {0}; read(fd[0], got, sizeof got - 1); close(fd[0]); waitpid(pid, 0, 0);
    unlink(p); rmdir(dir);
    int ok = !strcmp(got, want); bad += !ok;
    printf("%s %s：期望「压帧 弹提示 切模式 S2A_DOCKED ladder.txt 没有读数行」%s → 实 %s\n", ok ? "✓" : "✗", why, want, got);
}
int main(void) {
    one("帧率归游戏的款、局内一直慢：梯子不跑、不压帧", 0, NULL, 1, 180, 0, "-1 0 0 0 - 0");
    one("60 帧靠补丁、开局：放开 60 帧", 1, NULL, 1, 0, 0, "0 0 0 0 - 0");
    one("#1688 旧版 ladder.txt 记着底档：不读，照样从 60 帧起、文件原样", 1, "kind=1 tier=2", 1, 0, 0, "0 0 0 0 kind=1 tier=2 0");
    one("局内一直慢、有 GPU 读数：压回 30 帧、提示一次、不写 ladder.txt、不改运行模式", 1, NULL, 1, 600, 0, "1 1 0 0 - 0");
    one("局内一直慢、没有 GPU 读数：不降，照 60 帧跑；10 秒后说一次「没有 GPU 读数」", 1, NULL, 0, 600, 0, "0 0 0 0 - 1");
    one("压回 30 帧后玩家点再试 60 帧：放开 60 帧、不弹「已恢复」", 1, NULL, 1, 600, 1, "0 1 0 0 - 0");
    one("#48 P8 GPU 读数起局 0.5 秒后才到：之前不判、不说没有读数；之后照判，局内一直慢 → 压回 30 帧", 1, NULL, 2, 600, 0, "1 1 0 0 - 0");
    one("#48 P8 没有 GPU 读数、只跑 5 秒：不到 10 秒，不说没有读数", 1, NULL, 0, 5, 0, "0 0 0 0 - 0");
    one("#48 P8 反证：修前安卓口径（没有读数却恒报 0）、局内一直慢：被当成 GPU 忙 0%，压回 30 帧", 1, NULL, 3, 600, 0, "1 1 0 0 - 0");
    printf("%s t_qladder_host：%d 项不符\n", bad ? "✗" : "✓", bad);
    return bad ? 1 : 0;
}
