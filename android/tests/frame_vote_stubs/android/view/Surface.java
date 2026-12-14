package android.view;
public class Surface {
    public static final int FRAME_RATE_COMPATIBILITY_DEFAULT = 0;
    public static final int FRAME_RATE_COMPATIBILITY_FIXED_SOURCE = 1;
    public static final int CHANGE_FRAME_RATE_ALWAYS = 1;
    public int strategy = -1;
    public boolean valid = true;
    public int calls, compatibility;
    public float value;
    public void setFrameRate(float fps, int mode, int strategy) {
        if (android.os.Build.VERSION.SDK_INT < 31) throw new NoSuchMethodError("Surface.setFrameRate(float, int, int) before API 31");
        setFrameRate(fps, mode);
        this.strategy = strategy;
    }
    public boolean isValid() { return valid; }
    public void setFrameRate(float fps, int mode) { calls++; value = fps; compatibility = mode; }
}
