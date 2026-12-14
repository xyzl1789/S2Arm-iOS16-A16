// 帧内段间空（graphics/nvn/replay/rp_frame_gap.h）：宿主，确定性，期望手算（毫秒）。
#include <stdio.h>
#include "rp_frame_gap.h"
static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("【红】" __VA_ARGS__); printf("\n"); } } while (0)
int main(void) {
    static struct rp_gap g; const uint64_t ms = 1000000ull;
    // ① 起点 100、首段 102 交；两段设备钟 500..510、513..525（空 3、合计 22）；回调 128 → 报 125 = 100 + 2 + 22 + 1：首段交 2 与回调延迟 1 照报
    rp_gap_add(&g, 9, 500 * ms, 510 * ms); CHECK(rp_gap_idle(&g, 9) == 0, "① 一段：期望 0");
    rp_gap_add(&g, 9, 513 * ms, 525 * ms); CHECK(rp_gap_idle(&g, 9) == 3 * ms, "① 两段：期望 3");
    CHECK(rp_gap_report_tick(128 * ms * 12 / 625, rp_gap_idle(&g, 9), 19200000) == 125 * ms * 12 / 625, "① 报的时刻：期望 125 毫秒");
    // ② 乱序来的段（后做完的先交）：首尾与合计不变；没有时刻（t1 = 0）/ 回绕（t1 < t0）的段不动
    rp_gap_add(&g, 10, 513 * ms, 525 * ms); rp_gap_add(&g, 10, 0, 0); rp_gap_add(&g, 10, 520 * ms, 500 * ms); rp_gap_add(&g, 10, 500 * ms, 510 * ms); CHECK(rp_gap_idle(&g, 10) == 3 * ms, "② 乱序：期望 3");
    // ③ 重叠（读数不可信）：0；没有段的帧：0；环槽被 16 帧之后占用：旧帧 0、新帧从头算
    rp_gap_add(&g, 11, 500 * ms, 510 * ms); rp_gap_add(&g, 11, 505 * ms, 515 * ms); CHECK(rp_gap_idle(&g, 11) == 0, "③ 重叠：期望 0");
    CHECK(rp_gap_idle(&g, 12) == 0, "③ 没有段：期望 0");
    rp_gap_add(&g, 25, 900 * ms, 910 * ms); CHECK(rp_gap_idle(&g, 9) == 0 && rp_gap_idle(&g, 25) == 0, "③ 环槽换帧：期望 0 / 0");
    // ④ 减过头不动
    CHECK(rp_gap_report_tick(5, 1000 * ms, 19200000) == 5, "④ 减过头：期望不动");
    // ⑤ 真活（nvk_ts_true）：段 500..510、513..525。[502, 520] = 8 + 7 = 15；[500, 525] = 22；[511, 512]（全在空里）= 0；[503, 503] = 0；乱序来的段同
    static struct rp_gap h; uint64_t a = 99; const struct { uint64_t lo, hi, want; } q[] = {{502, 520, 15}, {500, 525, 22}, {511, 512, 0}, {503, 503, 0}};
    rp_gap_add(&h, 40, 513 * ms, 525 * ms); rp_gap_add(&h, 40, 500 * ms, 510 * ms);
    for (int k = 0; k < 4; k++) { a = 99; CHECK(rp_gap_active(&h, 40, q[k].lo * ms, q[k].hi * ms, &a) && a == q[k].want * ms, "⑤ 真活 %d：期望 %llu", k, (unsigned long long)q[k].want); }
    // ⑥ 取不到：首段头之前（回绕 / 读数不可信）、超过末段尾、a > b、别的帧、没有段、段重叠、记不全（65 段）
    CHECK(!rp_gap_active(&h, 40, 499 * ms, 520 * ms, &a), "⑥ 首段头之前"); CHECK(!rp_gap_active(&h, 40, 502 * ms, 526 * ms, &a), "⑥ 超过末段尾");
    CHECK(!rp_gap_active(&h, 40, 520 * ms, 502 * ms, &a), "⑥ 倒着"); CHECK(!rp_gap_active(&h, 41, 502 * ms, 520 * ms, &a), "⑥ 别的帧"); CHECK(!rp_gap_active(&h, 56, 502 * ms, 520 * ms, &a), "⑥ 环槽里是旧帧");
    rp_gap_add(&h, 42, 500 * ms, 510 * ms); rp_gap_add(&h, 42, 505 * ms, 515 * ms); CHECK(!rp_gap_active(&h, 42, 500 * ms, 515 * ms, &a), "⑥ 段重叠");
    for (int k = 0; k < RP_GAP_SEGS; k++) rp_gap_add(&h, 43, (600 + 2 * (uint64_t)k) * ms, (601 + 2 * (uint64_t)k) * ms);
    CHECK(rp_gap_active(&h, 43, 600 * ms, 601 * ms, &a) && a == 1 * ms, "⑥ 刚好 64 段"); rp_gap_add(&h, 43, 900 * ms, 901 * ms); CHECK(!rp_gap_active(&h, 43, 600 * ms, 601 * ms, &a), "⑥ 记不全");
    printf("%s t_frame_gap：%s\n", bad ? "✗" : "✓", bad ? "有不对" : "全过");
    if (bad) { printf("frame_gap：%d 处不对\n", bad); return 1; }
    printf("frame_gap 单测全过\n"); return 0;
}
