package local.fg.control;

import android.os.IBinder;
import android.view.SurfaceControl;

import java.lang.reflect.Field;

/**
 * Keeps the main screen at its highest refresh rate while the device is hot. At thermal status 4 (the ODIN3: 60 degrees at
 * the skin) Android asks SurfaceFlinger for at most 60 Hz, which leaves no room for new frames in a 60 fps game. This
 * replaces that wish and gives it back afterwards. The thermal limits of CPU and GPU, and the shutdown, are not touched.
 * The rate it goes back to is the one the system allowed before, so a user who chose 60 Hz keeps it.
 * The system sends its wish only when it changes, so it is checked every second.
 * It also keeps a faster screen (144, 165 Hz) at 120 Hz while a game of 60 fps or less is interpolated (pin(), Pin.java).
 */
class Rate extends DisplayOverride {
    static final int HOT = 4;  // PowerManager.THERMAL_STATUS_CRITICAL

    // The lowest rate apps may ask for, normally 0. Without this our wish could look just like the one the system sends when
    // the heat is over, and release() would bring back a limit that is gone.
    private static final float MARK = 1.5f;
    // The same for pin(): a broker that ended while it pinned 120 Hz must not take that for a heat limit.
    private static final float PIN = 1.25f;
    // An app in front that asks for a rate itself (YouTube) gets it even outside of the range we set, as long as apps may ask for
    // it. Where that left no room for new frames, the lowest rate apps may ask for goes up to this far below the kept one.
    private static final float TIGHT_MARK = 0.5f, TIGHT_PIN = 0.25f;

    private float usual = Float.MAX_VALUE;  // what the system allows when it is not hot
    private int lower;  // seconds it has allowed less than that
    private IBinder token;
    private long id;
    private Class<?> control;
    private boolean pinning;  // what is replaced is pin()'s, not a heat limit
    private boolean tight;    // and apps may not ask for less
    private boolean other;    // which of two marks that differ by next to nothing was set last: the same range again changes nothing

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

    /** The same with the rate of the panel, which since Android 14 may be higher than what is drawn. */
    String both() throws Throwable {
        Object info = info();
        final int active = info.getClass().getField("activeDisplayModeId").getInt(info);
        for (Object m : modes(info)) if (number(m, "id") == active) return now() + " Hz, panel " + rate(m);
        return now() + " Hz";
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
     * before. 120 Hz is preferred: a doubled 60 fps game does not fit into 144. `fallen`: as for pin().
     */
    boolean hold(boolean before, boolean fallen) throws Throwable {
        find();
        if (pinning) release();
        Object is = get();
        if (ours != null && is.equals(ours)) {
            if (tight == fallen) return true;  // a screen that stands still may take it up later
            is = system;
        }
        ours = null;
        Object info = info(), best = null, active = null;
        for (Object m : modes(info)) if (number(m, "id") == info.getClass().getField("activeDisplayModeId").getInt(info)) active = m;
        if (active == null) return false;
        for (Object m : modes(info)) {
            if (number(m, "width") != number(active, "width") || number(m, "height") != number(active, "height") || number(m, "group") != number(active, "group")) continue;
            if (before && rate(m) > usual + 1) continue;
            if (best == null || (even(m) == even(best) ? rate(m) > rate(best) : even(m))) best = m;
        }
        if (best == null || top(is) > rate(best) - 1) return false;  // no limit
        apply(is, make(is, (int) number(best, "id"), rate(best), fallen ? rate(best) - TIGHT_MARK : MARK));
        tight = fallen;
        return true;
    }

    /**
     * Call every second while it is not hot and Pin wants it: keeps a screen that runs faster than 120 Hz (144, 165) at its
     * 120 Hz mode of the same size, which holds 60 and 120 fps evenly. True while it is replaced. Nothing changes when the
     * system already allows 120 Hz or less (a heat limit, a user who chose 60 Hz), or there is no such mode.
     * `fallen`: the screen was seen at 60 Hz while the game filled it (Pin.fell()). Then a system that allows just 120 Hz counts,
     * too: allowed is not used. And apps may no longer ask for less: one in front that does (a video app, for the rate of its
     * video) would be followed all the same, but for a moment after a touch. `again`: set it anew though it is still in place.
     */
    boolean pin(boolean fallen, boolean again) throws Throwable {
        find();
        if (ours != null && !pinning) release();  // a replaced heat limit is the system's to bring back now that it is gone
        Object is = get();
        if (ours != null && is.equals(ours)) {
            if (tight == fallen && !(fallen && again)) return true;
            is = system;
        }
        ours = null;
        if (top(is) < (fallen ? 119 : 121)) return false;
        Object info = info(), active = null, best = null;
        for (Object m : modes(info)) if (number(m, "id") == info.getClass().getField("activeDisplayModeId").getInt(info)) active = m;
        if (active == null) return false;
        for (Object m : modes(info)) {
            if (number(m, "width") != number(active, "width") || number(m, "height") != number(active, "height") || number(m, "group") != number(active, "group")) continue;
            if (even(m)) best = m;
        }
        if (best == null) return false;
        apply(is, make(is, (int) number(best, "id"), rate(best), fallen ? rate(best) - TIGHT_PIN - ((other = again && !other) ? 0.005f : 0) : PIN));
        tight = fallen;
        pinning = true;
        return true;
    }

    @Override void release() throws Throwable {
        super.release();
        if (ours == null) pinning = false;
    }

    private static boolean even(Object mode) throws Throwable {
        return Math.abs(rate(mode) - 120) < 1;
    }

    @Override boolean marked(Object specs) throws Throwable {
        return marked(specs, MARK, TIGHT_MARK) || marked(specs, PIN, TIGHT_PIN);
    }

    private static boolean marked(Object specs, float loose, float below) throws Throwable {
        final float least = least(specs);
        return least == loose || Math.abs(most(specs) - least - below) < 0.01f;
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
            if (Boolean.FALSE.equals(ServerJars.known())) throw new IllegalStateException("system display library unusable here: " + ServerJars.note);
            control = ServerJars.load();
        }
        token = (IBinder) control.getMethod("getPhysicalDisplayToken", long.class).invoke(null, id);
        if (token == null) throw new IllegalStateException("no display token");
        // The broker before this one may have ended while it held the rate. The system is still hot then, or it would have
        // sent a new wish: take over, with the limit the system has for that.
        Object is = get(), low = null;
        if (marked(is, PIN, TIGHT_PIN)) {
            // The rate was pinned, not limited: give back the fastest mode of that size, the system sends its own wish soon.
            Object info = info(), active = null, top = null;
            for (Object m : modes(info)) if (number(m, "id") == info.getClass().getField("activeDisplayModeId").getInt(info)) active = m;
            for (Object m : modes(info)) {
                if (active != null && (number(m, "width") != number(active, "width") || number(m, "height") != number(active, "height"))) continue;
                if (top == null || rate(m) > rate(top)) top = m;
            }
            if (top == null) return;
            system = loose(make(is, (int) number(top, "id"), rate(top), 0));
            ours = is;
            pinning = true;
            return;
        }
        if (!marked(is, MARK, TIGHT_MARK)) return;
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
        final java.lang.reflect.Method old;
        try {
            old = SurfaceControl.class.getMethod("setDesiredDisplayModeSpecs", IBinder.class, specs.getClass());
        } catch (NoSuchMethodException e) {
            // Android 17: one call for several displays. The specs name the display, and the first argument is only a mark by which
            // a transaction can wait for the change; the system, too, sends a new one that nothing waits for.
            Object list = java.lang.reflect.Array.newInstance(specs.getClass(), 1);
            java.lang.reflect.Array.set(list, 0, specs);
            specs.getClass().getField("displayToken").set(specs, token);
            return (boolean) SurfaceControl.class.getMethod("setDesiredDisplayModeSpecs", IBinder.class, list.getClass()).invoke(null, new android.os.Binder(), list);
        }
        return (boolean) old.invoke(null, token, specs);
    }

    private static Object[] modes(Object info) throws Throwable {
        return (Object[]) info.getClass().getField("supportedDisplayModes").get(info);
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

    /** The highest rate apps may ask for. */
    private static float most(Object specs) throws Throwable {
        if (android.os.Build.VERSION.SDK_INT < 34) return number(specs, "appRequestRefreshRateMax");
        Object r = specs.getClass().getField("appRequestRanges").get(specs);
        return number(r.getClass().getField("physical").get(r), "max");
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

    /** The same specs with no lower limit on the rate, so the system may still go slower where it likes to. */
    private static Object loose(Object specs) throws Throwable {
        if (android.os.Build.VERSION.SDK_INT < 34) {
            specs.getClass().getField("primaryRefreshRateMin").setFloat(specs, 0);
            return specs;
        }
        Object ranges = specs.getClass().getField("primaryRanges").get(specs);
        for (String kind : new String[]{"physical", "render"}) {
            Object r = ranges.getClass().getField(kind).get(ranges);
            r.getClass().getField("min").setFloat(r, 0);
        }
        return specs;
    }

    // For trying it alone: CLASSPATH=<apk> app_process / local.fg.control.Rate <seconds>
    public static void main(String[] a) throws Throwable {
        Rate r = new Rate();
        System.out.println("thermal " + thermal() + ", " + r.now() + " Hz, " + r.get2());
        for (int k = 0; k < Integer.parseInt(a[0]); ++k) {
            System.out.println("hold " + r.hold(true, false));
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
