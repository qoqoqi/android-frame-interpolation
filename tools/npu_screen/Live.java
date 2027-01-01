import android.graphics.Rect; import android.os.*; import android.view.*; import java.lang.reflect.Method;
// The app's GPU engine on the test picture: same feed, same mirror display, same place on the panel as Out show. Live <dir> <s>
public class Live { static native Surface open(String dir, Surface out, int low, int high, boolean bypass, boolean trace); static native void run(double seconds, String dump);
    public static void main(String[] a) throws Throwable { System.load(a[0] + "/liblive.so"); Looper.prepareMainLooper(); Class<?> tc = SurfaceControl.Transaction.class; Rect full = new Rect(0, 0, 1920, 1080);
        Class<?> control = local.fg.control.ServerJars.load(); Method make = null; for (Method m : control.getMethods()) if (m.getName().equals("createVirtualDisplay") && (make == null || m.getParameterCount() > make.getParameterCount())) make = m;
        Class<?>[] kinds = make.getParameterTypes(); Object[] v = new Object[kinds.length]; for (int i = 0; i < kinds.length; ++i) v[i] = kinds[i] == String.class ? (Object) "fg_outtest" : kinds[i] == boolean.class ? (Object) false : (Object) 0f;
        IBinder d = (IBinder) make.invoke(null, v); SurfaceControl sc = Out.layer(tc, 0, 0x7ffffff5, 1920, 1080); SurfaceControl.Transaction t = new SurfaceControl.Transaction(); t.setFrameRate(sc, 120f, 0).apply();
        Surface in = open(a[0], new Surface(sc), 1, 3, false, true);
        tc.getMethod("setDisplaySurface", IBinder.class, Surface.class).invoke(t, d, in); tc.getMethod("setDisplayProjection", IBinder.class, int.class, Rect.class, Rect.class).invoke(t, d, 0, full, full); tc.getMethod("setDisplayLayerStack", IBinder.class, int.class).invoke(t, d, Out.STACK); t.apply();
        run(Double.parseDouble(a[1]), null); t.reparent(sc, null).apply(); control.getMethod("destroyVirtualDisplay", IBinder.class).invoke(null, d); System.out.flush(); Runtime.getRuntime().halt(0); } }
