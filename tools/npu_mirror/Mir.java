import android.graphics.Rect; import android.hardware.HardwareBuffer; import android.os.IBinder; import android.view.Surface; import android.view.SurfaceControl; import java.lang.reflect.Method;
// Mir <dir> <p|l|c> <engine 0|1> <seconds> <check 0|1>: a test picture on a layer stack of its own -> SurfaceFlinger display -> our buffers. Nothing of the real screen is read.
public class Mir {
    static native Surface open(String dir, int mode, int engine, int check); static native HardwareBuffer pic(String dir, int k); static native void close();
    static final int STACK = 77113;
    public static void main(String[] a) throws Throwable {
        System.load(a[0] + "/libmir.so"); android.os.Looper.prepareMainLooper();
        Class<?> control = local.fg.control.ServerJars.load(); Method make = null;
        for (Method m : control.getMethods()) if (m.getName().equals("createVirtualDisplay") && (make == null || m.getParameterCount() > make.getParameterCount())) make = m;
        Class<?>[] kinds = make.getParameterTypes(); Object[] v = new Object[kinds.length];
        for (int i = 0; i < kinds.length; ++i) v[i] = kinds[i] == String.class ? (Object) "fg_mirtest" : kinds[i] == boolean.class ? (Object) false : (Object) 0f;
        IBinder d = (IBinder) make.invoke(null, v);
        SurfaceControl.Builder b = new SurfaceControl.Builder().setName("fg_mirtest").setBufferSize(1920, 1080).setOpaque(true);
        SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(b, "Mir"); SurfaceControl sc = b.build();
        HardwareBuffer[] p = {pic(a[0], 0), pic(a[0], 1)}; Surface in = open(a[0], "plc".indexOf(a[1]), Integer.parseInt(a[2]), Integer.parseInt(a[4])); Class<?> tc = SurfaceControl.Transaction.class; Rect r = new Rect(0, 0, 1920, 1080);
        SurfaceControl.Transaction t = new SurfaceControl.Transaction();
        tc.getMethod("setLayerStack", SurfaceControl.class, int.class).invoke(t, sc, STACK); tc.getMethod("setDisplaySurface", IBinder.class, Surface.class).invoke(t, d, in);
        tc.getMethod("setDisplayProjection", IBinder.class, int.class, Rect.class, Rect.class).invoke(t, d, 0, r, r); tc.getMethod("setDisplayLayerStack", IBinder.class, int.class).invoke(t, d, STACK);
        t.setBuffer(sc, p[0]).setVisibility(sc, true).apply();
        long due = System.nanoTime(), end = due + (long) (Double.parseDouble(a[3]) * 1e9);
        for (int i = 1; due < end; ++i) { due += 16666667; long w = due - System.nanoTime(); if (w > 0) Thread.sleep(w / 1000000, (int) (w % 1000000)); t.setBuffer(sc, p[i & 1]).apply(); }
        close(); control.getMethod("destroyVirtualDisplay", IBinder.class).invoke(null, d); t.reparent(sc, null).apply(); System.out.flush(); Runtime.getRuntime().halt(0);
    }
}
