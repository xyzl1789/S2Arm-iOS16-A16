"""Windows 一键出包收尾行 → 作业里程碑（pack/jobs/milestones.py win_milestone，打 iPhone 包与出安卓包共用）。
#244 / #269：失败的步也打「[时刻] 步名：N 秒（rc=1）」，原先照样进下一段，直连库失败被错误摘要报成「编 App 与签名」。
用例取自玩家日志原文；期望按「成功收尾 = 进下一段、失败收尾不动」手写。安卓步名照 pack/orch/oneclick_win.py --target android 的步序手写。"""
import unittest

import jobcase  # noqa: F401  按其他 pack/jobs 单测的做法先导入，设好模块路径

import milestones as ms


class WinMilestoneTests(unittest.TestCase):
    def test_success_lines_advance(self):
        self.assertEqual(ms.win_milestone("[19:54:43] 播种：11.1 秒"), "refresh")
        self.assertEqual(ms.win_milestone("[19:56:14] 八个轻阶段：91.1 秒"), "direct")
        self.assertEqual(ms.win_milestone("[17:37:39] 抽取 + 直连库：900.2 秒"), "ipa")
        self.assertEqual(ms.win_milestone("[17:37:39] 抽取 + 直连库：900.2 秒（rc=0）"), "ipa")

    def test_start_lines_enter_running_stage_immediately(self):   # 社区贡献者补丁 #8 附带的用例
        self.assertEqual(ms.win_milestone("[19:54:32] 开始：播种"), "refresh")
        self.assertEqual(ms.win_milestone("[19:54:43] 开始：八个轻阶段"), "refresh")
        self.assertEqual(ms.win_milestone("[19:56:14] 开始：抽取 + 直连库（0100A）"), "direct")
        self.assertEqual(ms.win_milestone("[20:00:00] 开始：ipa 收尾"), "ipa")

    def test_failed_step_does_not_advance(self):   # #269 原文：失败停在「抽取 + 直连库」所属的 direct 段（编译着色器库），不进 ipa
        self.assertIsNone(ms.win_milestone("[19:56:15] 抽取 + 直连库：1.7 秒（rc=1）"))
        self.assertIsNone(ms.win_milestone("[03:09:42] 抽取 + 直连库：39.3 秒（rc=12）"))
        self.assertIsNone(ms.win_milestone("[19:56:14] 八个轻阶段：91.1 秒（rc=2）"))

    def test_other_lines_ignored(self):
        self.assertIsNone(ms.win_milestone("【红】direct_lib.log：rc=1；[直连库] 🔴 OpenGL 款要 glslangValidator"))
        self.assertIsNone(ms.win_milestone("[19:54:31] 判游戏解码器：0.0 秒"))


class AndroidWinMilestoneTests(unittest.TestCase):
    """--target android 的步名（最后一段 = android）：轻阶段与配置推导算准备资源（Mac 上同在「④ 刷新」里），抽取 + 直连库 = 编译着色器库，组工作根起 = 打安卓包"""
    def test_start_lines(self):
        want = [("[10:00:00] 开始：编 nx_unpack", None), ("[10:00:01] 开始：认游戏", None), ("[10:00:02] 开始：解包", None),
                ("[10:00:30] 开始：直连版本旁注", None), ("[10:00:31] 开始：判游戏解码器", None), ("[10:00:32] 开始：判运行时 GLSLC", None),
                ("[10:00:33] 开始：播种", "refresh"), ("[10:00:40] 开始：安卓轻阶段", "refresh"), ("[10:01:40] 开始：安卓 direct_profile", "refresh"),
                ("[10:01:50] 开始：抽取 + 直连库", "direct"), ("[10:05:00] 开始：组工作根", "android"), ("[10:05:10] 开始：安卓出包", "android")]
        self.assertEqual([(t, ms.win_milestone(t, "android")) for t, _ in want], want)

    def test_success_end_lines(self):
        want = [("[10:00:40] 播种：7.0 秒", "refresh"), ("[10:01:40] 安卓轻阶段：60.0 秒", "refresh"),
                ("[10:01:50] 安卓 direct_profile：10.0 秒", "direct"), ("[10:05:00] 抽取 + 直连库：190.0 秒", "android"),
                ("[10:00:30] 解包：28.0 秒", None), ("[10:05:10] 组工作根：10.0 秒", None)]
        self.assertEqual([(t, ms.win_milestone(t, "android")) for t, _ in want], want)

    def test_failed_end_lines_do_not_advance(self):
        for t in ("[10:01:50] 安卓 direct_profile：10.0 秒（rc=3）", "[10:05:00] 抽取 + 直连库：39.3 秒（rc=12）", "[10:01:40] 安卓轻阶段：60.0 秒（rc=1）"):
            self.assertIsNone(ms.win_milestone(t, "android"), t)

    def test_ios_table_never_lands_in_android_and_back(self):
        # 同一行按 iPhone 表进 ipa、按安卓表进 android：最后一段由调用方给，两张表互不串
        self.assertEqual(ms.win_milestone("[10:05:00] 开始：组工作根", "ipa"), "ipa")
        self.assertEqual(ms.win_milestone("[10:05:00] 开始：组工作根", "android"), "android")
        self.assertIsNone(ms.win_milestone("[10:01:40] 开始：安卓轻阶段", "ipa"))
        self.assertIsNone(ms.win_milestone("[10:01:40] 开始：八个轻阶段", "android"))


if __name__ == "__main__":
    unittest.main()
