package local.fg.control;

import android.os.IBinder;
import android.view.SurfaceControl;

import java.lang.reflect.Field;
import java.lang.reflect.Method;

/**
 * Keeps the main screen at its highest refresh rate while the device is hot. At thermal status 4 (the ODIN3: 60 degrees at
 * the skin) Android asks SurfaceFlinger for at most 60 Hz, which leaves no room for new frames in a 60 fps game. This
 * replaces that wish and gives it back afterwards. The thermal limits of CPU and GPU, and the shutdown, are not touched.
 * The rate it goes back to is the one the system allowed before, so a user who chose 60 Hz keeps it.
 * The system sends its wish only when it changes, so it is checked every second.
 * Once a 60 fps game or video was seen to fill the screen, an app's own wish for less (a video player asking for 60 Hz) is
 * overruled the same way: see Hold.
 */
class Rate extends DisplayOverride {
    static final int HOT = 4;  // PowerManager.THERMAL_STATUS_CRITICAL

    // The lowest rate apps may ask for, normally 0. Without this our wish could look just like the one the system sends when
    // the heat is over, and release() would bring back a limit that is gone.
    private static final float MARK = 1.5f;

    private float usual = Float.MAX_VALUE;  // what the system allows when it is not hot
    private int lower;  // seconds it has allowed less than that
    private boolean refused;  // the system does not take the range against an app's wish: do not ask every second
    private IBinder token;
    private long id;
    private Class<?> control;

    static int thermal() throws Throwable {
        Object s = Class.forName("android.os.IThermalService$Stub").getMethod("asInterface", IBinder.class)
                .invoke(null, Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, "thermalservice"));
        return (int) s.getClass().getMethod("getCurrentThermalStatus").invoke(s);
    }

    /** The refresh rate of the main screen, as SurfaceFlinger runs it. */
    float now() throws Throwable {
        find();
        Object info = info();
        final int active = info.getClass().getField("activeDisplayModeId").getInt(info);
        for (Object m : modes(info)) {
            if (number(m, "id") != active) continue;
            // since Android 14 the system may also draw less often than the panel refreshes
            return android.os.Build.VERSION.SDK_INT < 34 ? rate(m) : Math.min(rate(m), number(info, "renderFrameRate"));
        }
        return 0;
    }

    /** Call every second while it is not hot. */
    void cool() throws Throwable {
        release();
        find();
        final float top = top(get());
        // The limit may be there a moment before and after the status says hot. A lower rate counts only when it stays.
        lower = top < usual ? lower + 1 : 0;
        if (usual == Float.MAX_VALUE || top > usual || lower >= 10) usual = top;
    }

    /**
     * Call every second while the limit shall not count. True while it is replaced. `before`: at most the rate the system allowed
     * before, and only a limit of the system counts (heat). Without it an app's wish for less counts as well (Hold).
     * 120 Hz is preferred: a doubled 60 fps game does not fit into 144.
     */
    boolean hold(boolean before) throws Throwable {
        find();
        Object is = get();
        if (ours != null && is.equals(ours)) return true;  // a screen that stands still may take it up later
        ours = null;
        Object info = info(), best = null, active = null;
        for (Object m : modes(info)) if (number(m, "id") == info.getClass().getField("activeDisplayModeId").getInt(info)) active = m;
        if (active == null) return false;
        for (Object m : modes(info)) {
            if (number(m, "width") != number(active, "width") || number(m, "height") != number(active, "height") || number(m, "group") != number(active, "group")) continue;
            if (before && rate(m) > usual + 1) continue;
            if (best == null || (even(m) == even(best) ? rate(m) > rate(best) : even(m))) best = m;
        }
        if (best == null) return false;
        if (top(is) > rate(best) - 1) {  // no limit of the system
            if (before || refused || !Hold.appLowered(top(is), now(), least(is), rate(best))) return false;
            try {
                apply(is, raise(is, (int) number(best, "id"), Hold.appMark(rate(best))));
            } catch (IllegalStateException e) {  // the heat limit must still be watched
                System.out.println("refresh rate: an app's wish cannot be overruled, " + e.getMessage());
                refused = true;
                return false;
            }
            return true;
        }
        Object want = make(is, (int) number(best, "id"), rate(best), MARK);
        apply(is, want);
        return true;
    }

    private static boolean even(Object mode) throws Throwable {
        return Math.abs(rate(mode) - 120) < 1;
    }

    @Override boolean marked(Object specs) throws Throwable {
        final float least = least(specs);
        return least == MARK || Hold.isAppMark(least, rates(info()));
    }

    // ---- hidden interfaces, different up to Android 13 and since 14 ----

    private void find() throws Throwable {
        if (token != null) return;
        Class<?> g = Class.forName("android.hardware.display.DisplayManagerGlobal");
        Object i = g.getMethod("getDisplayInfo", int.class).invoke(g.getMethod("getInstance").invoke(null), 0);
        Object address = i.getClass().getField("address").get(i);
        id = (long) address.getClass().getMethod("getPhysicalDisplayId").invoke(address);
        if (android.os.Build.VERSION.SDK_INT < 34) {
            control = SurfaceControl.class;
        } else {
            ClassLoader cl = (ClassLoader) Class.forName("com.android.internal.os.ClassLoaderFactory")
                    .getMethod("createClassLoader", String.class, String.class, String.class, ClassLoader.class, int.class, boolean.class, String.class)
                    .invoke(null, "/system/framework/services.jar", null, null, ClassLoader.getSystemClassLoader(), 0, true, null);
            control = cl.loadClass("com.android.server.display.DisplayControl");
            Method lib = Runtime.class.getDeclaredMethod("loadLibrary0", Class.class, String.class);
            lib.setAccessible(true);
            lib.invoke(Runtime.getRuntime(), control, "android_servers");
        }
        token = (IBinder) control.getMethod("getPhysicalDisplayToken", long.class).invoke(null, id);
        if (token == null) throw new IllegalStateException("no display token");
        // The broker before this one may have ended while it held the rate. The system is still hot then, or it would have
        // sent a new wish: take over, with the limit the system has for that.
        Object is = get(), low = null;
        if (Hold.isAppMark(least(is), rates(info()))) {  // it kept the rate against an app: let apps ask for any rate again
            system = lower(is, rates(info()));
            ours = is;
            return;
        }
        if (least(is) != MARK) return;
        for (Object m : modes(info())) if (rate(m) < 61 && (low == null || rate(m) > rate(low))) low = m;
        if (low == null) return;
        system = make(is, (int) number(low, "id"), rate(low), 0);
        ours = is;
    }

    private Object info() throws Throwable {
        return android.os.Build.VERSION.SDK_INT < 34 ? SurfaceControl.class.getMethod("getDynamicDisplayInfo", IBinder.class).invoke(null, token)
                : SurfaceControl.class.getMethod("getDynamicDisplayInfo", long.class).invoke(null, id);
    }

    @Override Object get() throws Throwable {
        return SurfaceControl.class.getMethod("getDesiredDisplayModeSpecs", IBinder.class).invoke(null, token);
    }

    @Override boolean set(Object specs) throws Throwable {
        return (boolean) SurfaceControl.class.getMethod("setDesiredDisplayModeSpecs", IBinder.class, specs.getClass()).invoke(null, token, specs);
    }

    private static Object[] modes(Object info) throws Throwable {
        return (Object[]) info.getClass().getField("supportedDisplayModes").get(info);
    }

    private static float[] rates(Object info) throws Throwable {
        final Object[] m = modes(info);
        final float[] r = new float[m.length];
        for (int k = 0; k < m.length; ++k) r[k] = rate(m[k]);
        return r;
    }

    private static float number(Object o, String field) throws Throwable {
        return ((Number) o.getClass().getField(field).get(o)).floatValue();
    }

    private static float rate(Object mode) throws Throwable {
        for (Field f : mode.getClass().getFields()) if (f.getName().equals("peakRefreshRate") || f.getName().equals("refreshRate")) return f.getFloat(mode);
        throw new NoSuchFieldException("refresh rate");
    }

    private static float top(Object specs) throws Throwable {
        if (android.os.Build.VERSION.SDK_INT < 34) return number(specs, "primaryRefreshRateMax");
        Object r = specs.getClass().getField("primaryRanges").get(specs);
        return Math.min(number(r.getClass().getField("physical").get(r), "max"), number(r.getClass().getField("render").get(r), "max"));
    }

    private static float least(Object specs) throws Throwable {
        if (android.os.Build.VERSION.SDK_INT < 34) return number(specs, "appRequestRefreshRateMin");
        Object r = specs.getClass().getField("appRequestRanges").get(specs);
        return number(r.getClass().getField("physical").get(r), "min");
    }

    private static Object make(Object from, int mode, float rate, float least) throws Throwable {
        Class<?> c = from.getClass();
        Object to = c.getConstructor(c).newInstance(from);
        c.getField("defaultMode").setInt(to, mode);
        if (android.os.Build.VERSION.SDK_INT < 34) {
            for (String f : new String[]{"primaryRefreshRateMin", "primaryRefreshRateMax"}) c.getField(f).setFloat(to, rate);
            c.getField("appRequestRefreshRateMin").setFloat(to, least);
            c.getField("appRequestRefreshRateMax").setFloat(to, rate);
            return to;
        }
        for (String part : new String[]{"primaryRanges", "appRequestRanges"}) {
            Object ranges = c.getField(part).get(to);
            for (String kind : new String[]{"physical", "render"}) {
                Object r = ranges.getClass().getField(kind).get(ranges);
                r.getClass().getField("min").setFloat(r, part.startsWith("primary") ? rate : least);
                r.getClass().getField("max").setFloat(r, rate);
            }
        }
        return to;
    }

    // Only the lowest rates change, that apps may ask for and that of the primary range (Hold), and the mode SurfaceFlinger
    // starts from. The highest ones, which are the limits of the system, stay.
    private static Object raise(Object from, int mode, float least) throws Throwable {
        Class<?> c = from.getClass();
        Object to = c.getConstructor(c).newInstance(from);
        c.getField("defaultMode").setInt(to, mode);
        if (android.os.Build.VERSION.SDK_INT < 34) {
            c.getField("appRequestRefreshRateMin").setFloat(to, least);
            c.getField("primaryRefreshRateMin").setFloat(to, Hold.primary(number(from, "primaryRefreshRateMin"), least));
            return to;
        }
        for (Object r : ranges(to, "appRequestRanges")) r.getClass().getField("min").setFloat(r, least);
        for (Object r : ranges(to, "primaryRanges")) r.getClass().getField("min").setFloat(r, Hold.primary(number(r, "min"), least));
        return to;
    }

    // What raise() was given, as far as it can be told from what it made: apps may ask for any rate again.
    private static Object lower(Object from, float[] modes) throws Throwable {
        Class<?> c = from.getClass();
        Object to = c.getConstructor(c).newInstance(from);
        if (android.os.Build.VERSION.SDK_INT < 34) {
            c.getField("appRequestRefreshRateMin").setFloat(to, 0);
            c.getField("primaryRefreshRateMin").setFloat(to, Hold.primaryAfter(number(from, "primaryRefreshRateMin"), modes));
            return to;
        }
        for (Object r : ranges(to, "appRequestRanges")) r.getClass().getField("min").setFloat(r, 0);
        for (Object r : ranges(to, "primaryRanges")) r.getClass().getField("min").setFloat(r, Hold.primaryAfter(number(r, "min"), modes));
        return to;
    }

    private static Object[] ranges(Object specs, String part) throws Throwable {
        Object both = specs.getClass().getField(part).get(specs);
        return new Object[]{both.getClass().getField("physical").get(both), both.getClass().getField("render").get(both)};
    }

    // For trying it alone: CLASSPATH=<apk> app_process / local.fg.control.Rate <seconds> [app]
    // With `app` it also keeps the rate against an app's wish, as while a game fills the screen.
    public static void main(String[] a) throws Throwable {
        Rate r = new Rate();
        final boolean app = a.length > 1 && a[1].equals("app");
        System.out.println("thermal " + thermal() + ", " + r.now() + " Hz, " + r.get2());
        for (int k = 0; k < Integer.parseInt(a[0]); ++k) {
            System.out.println("hold " + r.hold(!app));
            Thread.sleep(1000);
            System.out.println("  " + r.now() + " Hz, " + r.get2());
        }
        r.release();
        Thread.sleep(1000);
        System.out.println("released: " + r.now() + " Hz, " + r.get2());
        System.exit(0);
    }

    private Object get2() throws Throwable {
        find();
        return get();
    }
}
