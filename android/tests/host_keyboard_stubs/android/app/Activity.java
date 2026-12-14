package android.app;
import java.util.concurrent.CountDownLatch;
public class Activity {
    public boolean finishing, destroyed, queue;
    public volatile Runnable queued;
    public CountDownLatch posted = new CountDownLatch(1);
    public void runOnUiThread(Runnable r) { if (queue) { queued=r; posted.countDown(); } else r.run(); }
    public boolean isFinishing() { return finishing; }
    public boolean isDestroyed() { return destroyed; }
    public String getString(int id) { return "string#" + id; }   // 文案走资源（R.string.keyboard_*），替身只回资源号
}
