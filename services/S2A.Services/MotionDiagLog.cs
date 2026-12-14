using System;
using System.Numerics;

namespace S2A.Services
{
    // 体感诊断（#1671）：每位玩家每一路按样本时间戳满 1 秒出一行——宿主换算后、写进游戏 IMU 前的加速度均值、
    //   扣零偏后的角速度均值与各轴绝对值峰值、当前零偏、样式。只在诊断开关打开时建（ControllerFeedback.s_motionLog）
    internal sealed class MotionDiagLog
    {
        private sealed class Slot { public long T0, Start; public int N; public Vector3 Accel, Gyro, Peak; }
        private readonly Slot[] _slots = new Slot[9 * 3];   // 玩家 1–8 + 掌机 × 单一 / 左 / 右三路

        // player：PlayerIndex 数值（0–7 玩家、8 掌机）；imuSensor：-1 单一体感源、0 左只、1 右只。满 1 秒回一行，否则回 null
        public string Add(int player, int imuSensor, string style, Vector3 accel, Vector3 gyro, Vector3 bias, bool learned, long timestampUs)
        {
            int p = Math.Clamp(player, 0, 8);
            Slot s = _slots[p * 3 + Math.Clamp(imuSensor, -1, 1) + 1] ??= new Slot { T0 = timestampUs, Start = timestampUs };
            s.N++; s.Accel += accel; s.Gyro += gyro; s.Peak = Vector3.Max(s.Peak, Vector3.Abs(gyro));
            if (timestampUs - s.Start < 1_000_000) return null;
            Vector3 a = s.Accel / s.N, g = s.Gyro / s.N;
            string side = imuSensor == 1 ? "右" : imuSensor == 0 ? "左" : "单";
            string line = $"[体感诊断] t={(timestampUs - s.T0) / 1_000_000}s player={p} {side}路 样式={style} 笔数={s.N} " +
                $"加速度均值g=({a.X:F2},{a.Y:F2},{a.Z:F2}) 角速度均值=({g.X:F1},{g.Y:F1},{g.Z:F1}) 峰值=({s.Peak.X:F0},{s.Peak.Y:F0},{s.Peak.Z:F0}) 度/秒 " +
                $"零偏{(learned ? "" : "（未学到）")}=({bias.X:F2},{bias.Y:F2},{bias.Z:F2})";
            s.Start = timestampUs; s.N = 0; s.Accel = s.Gyro = s.Peak = Vector3.Zero;
            return line;
        }
    }
}
