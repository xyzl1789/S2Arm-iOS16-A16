package android.os;

/** 宿主测试替身：SDK_INT 故意非 final，测试改它走版本判断的两边（真 SDK 的 SDK_INT 是运行时读的，不内联）。缺省 = 现行 targetSdk。 */
public class Build {
    public static class VERSION {
        public static int SDK_INT = 36;
    }
}
