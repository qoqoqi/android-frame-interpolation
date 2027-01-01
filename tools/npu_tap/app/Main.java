package local.fg.sample;
import android.app.Activity; import android.graphics.*; import android.os.*; import android.util.Log; import android.view.*;
/** Own moving picture at 60 pictures a second, as a game would queue it. The moment it is drawn is written into its top edge (32 blocks, microseconds). */
public final class Main extends Activity implements SurfaceHolder.Callback {
    private volatile boolean on; private SurfaceView v;
    @Override public void onCreate(Bundle b) { super.onCreate(b); getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); getWindow().getAttributes().layoutInDisplayCutoutMode = 3; v = new SurfaceView(this); v.getHolder().setFixedSize(1920, 1080); v.getHolder().setFormat(PixelFormat.RGBA_8888); v.getHolder().addCallback(this); setContentView(v); v.setSystemUiVisibility(0x1706); }
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int ht) {}
    @Override public void surfaceDestroyed(SurfaceHolder h) { on = false; }
    @Override public void surfaceCreated(SurfaceHolder h) { on = true; final HandlerThread t = new HandlerThread("draw", -8); t.start(); new Handler(t.getLooper()).post(() -> { final Bitmap soft; try { soft = BitmapFactory.decodeStream(getAssets().open("p.png")); } catch (java.io.IOException e) { throw new RuntimeException(e); } final Bitmap p = soft.copy(Bitmap.Config.HARDWARE, false);
        final int work = getIntent().getIntExtra("work", 0); final Paint thin = new Paint(); thin.setAlpha(200); final Paint black = new Paint(), white = new Paint(); black.setColor(0xff000000); white.setColor(0xffffffff); final Choreographer c = Choreographer.getInstance(); final long[] last = {0}; final int[] n = {0}; final StringBuilder s = new StringBuilder();
        c.postFrameCallback(new Choreographer.FrameCallback() { public void doFrame(long f) { if (!on) { t.quit(); return; } c.postFrameCallback(this); if (f - last[0] < 12500000) return; last[0] = f; final int k = n[0]++ % 160, o = k < 80 ? k : 160 - k; final long at = System.nanoTime(); final int code = (int) (at / 1000);
            final Canvas q = h.lockHardwareCanvas(); for (int i = 0; i < work; i++) q.drawBitmap(p, -i % 300, -i % 200, thin); q.drawBitmap(p, -4 * o, -o, null); for (int i = 0; i < 32; i++) q.drawRect(i * 32, 0, i * 32 + 32, 16, (code >>> i & 1) != 0 ? white : black); h.unlockCanvasAndPost(q);
            s.append(at).append(' ').append(System.nanoTime()).append(';'); if (n[0] % 30 == 0) { Log.e("fgsample", s.toString()); s.setLength(0); } } }); }); }
}
