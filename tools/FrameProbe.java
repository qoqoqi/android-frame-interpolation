import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.view.Choreographer;
import android.view.Surface;
import android.view.SurfaceControl;

import java.lang.reflect.Method;
import java.nio.file.Files;
import java.nio.file.Paths;

// Runs as a short-lived shell process. No Activity, permissions or persistent settings.
public class FrameProbe implements Choreographer.FrameCallback {
    static final int[] SWEEP = {60, 65, 70, 79, 63};
    final Paint paint = new Paint();
    final Surface input;
    final int fps;
    long start, last = -1;
    int previous;
    int tick;
    int jitterBeat;
    boolean stall;

    // At 120 Hz, omit one update in every 60. The previous picture lasts
    // four callbacks and the animation catches up without an extra redraw.
    static long stallIndex(long tick) {
        long frame = tick / 2;
        return frame % 60 == 59 ? frame - 1 : frame;
    }

    FrameProbe(Surface input, int fps) {
        this.input = input;
        this.fps = fps;
    }

    @Override public void doFrame(long ns) {
        if (start == 0) start = ns;
        long elapsed = ns - start;
        int rate = fps;
        if (rate == 0) {
            rate = SWEEP[(int) (elapsed / 2000000000L % SWEEP.length)];
        }
        long index = elapsed * rate / 1000000000L;
        // Alternate one refresh late and on time, keeping the content at 30 fps.
        if (stall) {
            index = stallIndex(tick++);
        } else if (jitterBeat > 0) {
            int cycle = jitterBeat * 2;
            index = 2L * (tick / cycle) + (tick % cycle > jitterBeat ? 1 : 0);
            ++tick;
        }
        if (rate != previous || index != last) {
            previous = rate;
            last = index;
            Canvas c = input.lockHardwareCanvas();
            try {
                float w = Live.W, h = Live.H, u = w / 16;
                float time = stall || jitterBeat > 0 ? index / (float) rate : elapsed / 1e9f;
                // Continuous pan, a crossing foreground object, fine edges and a stationary HUD.
                c.drawColor(0xff122039);
                paint.setColor(0xff405a76);
                for (float x = (time * 4 % 1 - 1) * u; x < w; x += u)
                    c.drawRect(x, 0, x + u * .19f, h, paint);
                paint.setColor(0xffffad58);
                c.drawCircle(w * (.5f + .42f * (float) Math.sin(time * 1.8)), h / 2, h / 8, paint);
                paint.setColor(0xff71ebd5);
                c.drawRect(w * .49f, h * .23f, w * .51f, h * .77f, paint);
                for (int i = 0; i < 12; ++i)
                    c.drawRect(u + i * 8, h * .1f, u + i * 8 + 3, h * .18f, paint);
            } finally {
                input.unlockCanvasAndPost(c);
            }
        }
        Choreographer.getInstance().postFrameCallback(this);
    }

    public static void main(String[] a) throws Throwable {
        Class<?> dm = Class.forName("android.hardware.display.DisplayManagerGlobal");
        Object info = dm.getMethod("getDisplayInfo", int.class).invoke(dm.getMethod("getInstance").invoke(null), 0);
        Class<?> type = info.getClass();
        Live.W = type.getField("logicalWidth").getInt(info);
        Live.H = type.getField("logicalHeight").getInt(info);
        float hz = (float) type.getMethod("getRefreshRate").invoke(info);
        System.out.println("DISPLAY " + Live.W + " " + Live.H + " " + hz);
        if (a[1].equals("check")) {
            System.out.println("STATE " + type.getField("state").getInt(info));
            System.exit(0);
        }
        if (type.getField("state").getInt(info) != 2) throw new IllegalStateException("Turn on the screen first");
        boolean stall = a[1].equals("stall60");
        if (stall && Math.abs(hz - 120) > 1)
            throw new IllegalArgumentException("stall60 requires a 120 Hz display");
        boolean jitter = a[1].equals("jitter30");
        if (jitter && Math.abs(hz - 60) > 1 && Math.abs(hz - 120) > 1)
            throw new IllegalArgumentException("jitter30 requires a 60 or 120 Hz display");
        Method build = Class.forName("local.fg.control.Plan").getDeclaredMethod("build", int.class, int.class, boolean.class);
        build.setAccessible(true);
        Files.write(Paths.get(a[0], "plan.bin"), (byte[]) build.invoke(null, Live.W, Live.H, false));
        Files.write(Paths.get(a[0], "light.bin"), (byte[]) build.invoke(null, Live.W, Live.H, true));
        if (a[1].equals("game")) {
            Live.main(new String[]{a[0], a[2], "auto", a[3] + "-trace"});
            return;
        }
        System.load(a[0] + "/liblive.so");
        Looper.prepareMainLooper();
        SurfaceControl.Builder b = new SurfaceControl.Builder().setName("FrameProbe")
                .setBufferSize(Live.W, Live.H).setOpaque(true);
        SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(b, "FrameProbe");
        Live.sc = b.build();
        SurfaceControl.Transaction tr = new SurfaceControl.Transaction();
        tr.getClass().getMethod("setLayerStack", SurfaceControl.class, int.class).invoke(tr, Live.sc, 0);
        tr.setLayer(Live.sc, 0x7ffffff0).setVisibility(Live.sc, true).apply();
        Surface in = Live.open(a[0], new Surface(Live.sc), 1, 3, a[3].equals("bypass"), true);
        Live.refresh(hz);
        FrameProbe probe = new FrameProbe(in, stall ? 60 : jitter ? 30 : a[1].equals("sweep") ? 0 : Integer.parseInt(a[1]));
        probe.stall = stall;
        if (jitter) probe.jitterBeat = Math.round(hz / 30);
        HandlerThread thread = new HandlerThread("pattern");
        thread.start();
        new Handler(thread.getLooper()).post(() -> Choreographer.getInstance().postFrameCallback(probe));
        Live.run(Double.parseDouble(a[2]), null);
        System.exit(0);
    }
}
