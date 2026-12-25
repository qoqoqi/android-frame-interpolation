// Starts live interpolation from an adb shell process (uid 2000). No root, nothing installed, no setting changed.
// The gesture bar is hidden while it runs.
// CLASSPATH=<dir>/live.dex app_process / Live <dir> <seconds> <lead> <mode> [dump file]
//   lead: refreshes from capture to the first frame made from it, or auto (1 to 3, as low as the device keeps up with)
//   mode: interp | bypass (captured frames only); add -trace for one line per real frame,
//         or -watch to end when the standard input closes and draw what
//         it says (../app): "HUD <x> <y> <width> <height> <dp> <fps in> <fps out>" or "HUD off", "HZ <rate>".
// Environment: the switches in docs/FLAGS.md.
// Ends by itself. The overlay and the mirror belong to this process and vanish with it, also if it is killed.
// The overlay is above all apps but takes no input: touch and buttons still reach the game.

import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.os.IBinder;
import android.os.Looper;
import android.view.Surface;
import android.view.SurfaceControl;

import java.lang.reflect.Method;

public class Live {
    static final int DISPLAY = 0;
    static int W, H;  // the size the plan was built for
    static int screenW, screenH;  // that of the screen: the same, or larger, and then the display hardware draws our picture larger

    static native Surface open(String dir, Surface out, int low, int high, boolean bypass, boolean trace);

    static native void run(double seconds, String dump);

    static native boolean drawHud(java.nio.ByteBuffer px, int x, int y, int w, int h);  // in our own picture; false: too large

    static native void refresh(double hz);  // the screen runs at another rate now

    static final int STACK = 0x4647;  // any number no display uses
    static Class<?> control;
    static SurfaceControl copy, root;
    static SurfaceControl sc;  // our own picture
    static SurfaceControl immediateLayer;
    static Surface immediateSurface;
    static IBinder token;      // mirror known to SurfaceFlinger only
    static VirtualDisplay vd;  // fallback: a display every app hears about
    static final java.util.List<Object> organizers = new java.util.ArrayList<>();  // keep the surfaces below valid
    static SurfaceControl apps;  // the part of the screen that holds apps and the keyboard, without system bars
    static SurfaceControl bar;   // the gesture bar

    // System bars sit above the apps in the window hierarchy. A gesture bar that fades all the time makes the system
    // compose a mirror of the whole screen on the GPU at the full refresh rate, which starves the interpolation.
    // The shell may ask for the surface of a display area nobody else manages; this one spans the app layers.
    static void findApps() {
        try {
            apps = area("FEATURE_HIDE_DISPLAY_CUTOUT", "HideDisplayCutout:0:");
        } catch (Throwable e) {
            System.out.println("mirroring the system bars too (" + (e.getCause() != null ? e.getCause() : e) + ")");
        }
    }

    // The same bar is also drawn on the real screen. With something new in every refresh the display never catches up
    // once it has missed one, and all frames stay 8 ms late. So the bar is hidden while we run; buttons are left alone.
    // The system puts it back when this process ends, however it ends.
    static void hideBar() {
        if (System.getenv("FG_KEEPBAR") != null) {
            System.out.println("gesture bar stays (switched off in the app)");
            return;
        }
        try {
            final Process settings = Runtime.getRuntime().exec(new String[]{"settings", "get", "secure", "navigation_mode"});
            final String mode;
            try (java.util.Scanner read = new java.util.Scanner(settings.getInputStream())) {
                mode = read.hasNext() ? read.next() : "";
            } finally {
                settings.destroy();
            }
            if (!mode.equals("2")) return;
            bar = area("FEATURE_WINDOW_TOKENS", "Leaf:24:");
            try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
                t.setVisibility(bar, false).apply();
            }
            System.out.println("gesture bar hidden until the end");
        } catch (Throwable e) {
            System.out.println("gesture bar stays (" + (e.getCause() != null ? e.getCause() : e) + ")");
        }
    }

    static volatile boolean stopping;

    // The control app closes our input to stop us. The screen goes back at once, but the display areas are handed back
    // only after a pause: giving them back makes the window manager move every window token, the wallpaper's too, to
    // new surfaces, and if that lands in the middle of the switch to the next app, the end of that switch can put the
    // wallpaper back on the surface that was just removed. On an Odin3 the home screen then showed no wallpaper (#30).
    static void finish() {
        stopping = true;
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
            if (sc != null) t.setVisibility(sc, false);
            if (root != null) t.setVisibility(root, false);
            if (hud != null) t.setVisibility(hud, false);
            if (bar != null) t.setVisibility(bar, true);
            t.apply();
        } catch (Throwable e) {
            System.out.println("putting the screen back: " + (e.getCause() != null ? e.getCause() : e));
        }
        if (!organizers.isEmpty()) {
            try {
                Thread.sleep(1500);
            } catch (InterruptedException ignored) {  // leave now then
            }
            for (Object organizer : organizers) {
                try {
                    organizer.getClass().getMethod("unregisterOrganizer").invoke(organizer);
                } catch (Throwable e) {  // the system takes it back when we end
                    System.out.println("display area: " + (e.getCause() != null ? e.getCause() : e));
                }
            }
        }
        System.exit(0);
    }

    static SurfaceControl area(String feature, String name) throws Throwable {
        Class<?> c = Class.forName("android.window.DisplayAreaOrganizer");
        Object o = c.getConstructor(java.util.concurrent.Executor.class).newInstance((java.util.concurrent.Executor) Runnable::run);
        java.util.List<?> areas = (java.util.List<?>) c.getMethod("registerOrganizer", int.class).invoke(o, c.getField(feature).getInt(null));
        organizers.add(o);
        for (Object a : areas) {
            Object info = a.getClass().getMethod("getDisplayAreaInfo").invoke(a);
            SurfaceControl s = (SurfaceControl) a.getClass().getMethod("getLeash").invoke(a);
            if (info.getClass().getField("displayId").getInt(info) == DISPLAY && s.toString().contains(name)) return s;
        }
        throw new IllegalStateException("no area " + name);
    }

    static void fonts() throws Throwable {
        Class<?> t = android.graphics.Typeface.class;
        try {
            t.getMethod("loadPreinstalledSystemFontMap").invoke(null);
        } catch (java.lang.reflect.InvocationTargetException e) {
            // a Lenovo tablet with Android 16 lets only apps read the new font list; the old one is open to all
            Class<?> f = Class.forName("android.graphics.fonts.SystemFonts");
            Object list = f.getMethod("getSystemPreinstalledFontConfigFromLegacyXml").invoke(null);
            Object families = f.getMethod("buildSystemFallback", list.getClass()).invoke(null, list);
            t.getMethod("setSystemFontMap", java.util.Map.class).invoke(null, f.getMethod("buildSystemTypefaces", list.getClass(), java.util.Map.class).invoke(null, list, families));
        }
    }

    // The frame rate window. While our picture is shown it is drawn into it (live.cpp), so the system has one layer less and
    // nothing to arrange anew: as a layer that changes every second it made a Xiaomi tablet flash black. Only while our
    // picture is away it is a layer. Neither is captured. Touches go to a window of the app at the same place.
    static SurfaceControl hud;
    static Surface hudSurface;
    static android.graphics.Bitmap hudPicture;
    static java.nio.ByteBuffer hudPixels;
    static String hudText = "", hudDrawn = "";  // what the picture and the layer show
    static boolean hudOff, hudWanted, hudVisible, hudInside = true;
    static boolean overlayShown = true;
    static int hudX, hudY, layerX, layerY;

    static synchronized void hud(String[] s) throws Throwable {
        if (hudOff || !s[0].equals("HUD")) return;
        hudWanted = s.length >= 8;
        if (!hudWanted) {
            drawHud(null, 0, 0, 0, 0);
            hudText = "";
        } else {
            // from pixels of the screen to ours
            final float across = W / (float) screenW, down = H / (float) screenH;
            final int w = Math.max(1, Math.round(Integer.parseInt(s[3]) * across)), h = Math.max(1, Math.round(Integer.parseInt(s[4]) * down));
            hudX = Math.round(Float.parseFloat(s[1]) * across);
            hudY = Math.round(Float.parseFloat(s[2]) * down);
            final String text = s[6] + " " + s[7] + " " + w + "x" + h;
            final boolean fresh = !hudText.equals(text);
            if (fresh) paint(w, h, Float.parseFloat(s[5]) * across, s[6], s[7]);
            hudInside = drawHud(fresh ? hudPixels : null, hudX, hudY, w, h);
            hudText = text;
        }
        // closed right away: once a second, each left for the garbage collector held native memory until it ran
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
            if (hudLayer(t)) t.apply();
        }
    }

    static void paint(int w, int h, float dp, String in, String out) throws Throwable {
        if (hudPicture == null) {
            // apps get their fonts from the process they are forked from; drawing text without any ends the process
            fonts();
            if (android.graphics.Typeface.DEFAULT == null || android.graphics.Typeface.DEFAULT_BOLD == null) throw new IllegalStateException("no fonts");
        }
        if (hudPicture == null || hudPicture.getWidth() != w || hudPicture.getHeight() != h) {
            hudPicture = android.graphics.Bitmap.createBitmap(w, h, android.graphics.Bitmap.Config.ARGB_8888);
            hudPixels = java.nio.ByteBuffer.allocateDirect(w * h * 4);
        }
        final android.graphics.Canvas c = new android.graphics.Canvas(hudPicture);
        final android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        c.drawColor(0, android.graphics.PorterDuff.Mode.CLEAR);
        p.setColor(0xD90E1514);
        c.drawRoundRect(0, 0, w, h, 12 * dp, 12 * dp, p);
        p.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        p.setTextSize(25 * dp);
        p.setColor(0xFF4DD0C4);
        c.drawText(out, 12 * dp, 27 * dp, p);
        final float n = p.measureText(out);
        p.setTypeface(android.graphics.Typeface.DEFAULT);
        p.setTextSize(13 * dp);
        c.drawText("fps", 16 * dp + n, 27 * dp, p);
        p.setTextSize(12 * dp);
        p.setColor(0xFFC6D3D0);
        c.drawText("원본 " + in, 12 * dp, 44 * dp, p);
        hudPixels.rewind();
        hudPicture.copyPixelsToBuffer(hudPixels);  // R, G, B, A, colour times alpha
    }

    // The layer, if it is needed now. Says whether the transaction has something to apply.
    static boolean hudLayer(SurfaceControl.Transaction t) throws Throwable {
        final boolean show = hudWanted && !hudText.isEmpty() && !(overlayShown && hudInside);
        boolean any = show != hudVisible;
        if (show) {
            if (hud == null) {
                SurfaceControl.Builder b = new SurfaceControl.Builder().setName("fg_hud").setBufferSize(hudPicture.getWidth(), hudPicture.getHeight()).setFormat(PixelFormat.RGBA_8888);
                SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(b, "Live");
                hud = b.build();
                hudSurface = new Surface(hud);
                Class<?> tc = SurfaceControl.Transaction.class;
                tc.getMethod("setLayerStack", SurfaceControl.class, int.class).invoke(t, hud, DISPLAY);
                tc.getMethod("setTrustedOverlay", SurfaceControl.class, boolean.class).invoke(t, hud, true);
                if (apps != null) tc.getMethod("setRelativeLayer", SurfaceControl.class, SurfaceControl.class, int.class).invoke(t, hud, apps, 2);
                else t.setLayer(hud, 0x7ffffff1);
                stretch(t, hud);
                layerX = Integer.MIN_VALUE;
            }
            if (!hudDrawn.equals(hudText)) {
                // Drawn by the GPU: the display hardware cannot rotate what lockCanvas makes (seen on the Duo), and one such layer
                // sends the whole screen through the GPU.
                android.graphics.Canvas c;
                try {
                    c = hudSurface.lockHardwareCanvas();
                } catch (RuntimeException e) {
                    c = hudSurface.lockCanvas(null);
                }
                try {
                    c.drawColor(0, android.graphics.PorterDuff.Mode.CLEAR);
                    c.drawBitmap(hudPicture, 0, 0, null);
                } finally {
                    hudSurface.unlockCanvasAndPost(c);
                }
                hudDrawn = hudText;
            }
            if (layerX != hudX || layerY != hudY) {
                layerX = hudX;
                layerY = hudY;
                t.setPosition(hud, hudX * (screenW / (float) W), hudY * (screenH / (float) H));
                any = true;
            }
        }
        if (hud != null) t.setVisibility(hud, show);
        hudVisible = show;
        return any && hud != null;
    }

    // Called by run(): with nothing to interpolate the overlay goes away, and the mirror most of the time.
    static synchronized void layers(boolean overlay, boolean mirror) {
        if (stopping) return;  // finish() has put the screen back; the frames still in flight must not show it again
        overlayShown = overlay;
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction().setVisibility(sc, overlay)) {
            if (root != null) t.setVisibility(root, mirror);
            try {
                if (!hudOff) hudLayer(t);
            } catch (Throwable e) {  // the picture matters more
                System.out.println("frame rate window: " + (e.getCause() != null ? e.getCause() : e));
            }
            t.apply();
        }
    }

    // One of our pixels covers this much of the screen.
    static void stretch(SurfaceControl.Transaction t, SurfaceControl s) throws Throwable {
        if (W == screenW && H == screenH) return;
        SurfaceControl.Transaction.class.getMethod("setMatrix", SurfaceControl.class, float.class, float.class, float.class, float.class)
                .invoke(t, s, screenW / (float) W, 0f, 0f, screenH / (float) H);
    }

    // A Surface which has never received a scheduled Vulkan timestamp.
    static Surface latencySurface(boolean enabled) {
        if (enabled && immediateLayer == null) {
            immediateLayer = new SurfaceControl.Builder().setName("fg_low_latency")
                    .setParent(sc).setBufferSize(W, H).setFormat(PixelFormat.RGBA_8888).setOpaque(true).build();
            immediateSurface = new Surface(immediateLayer);
        }
        if (immediateLayer != null) try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
            t.setLayer(immediateLayer, 1).setVisibility(immediateLayer, enabled).apply();
        }
        return enabled ? immediateSurface : null;
    }

    // The system's native code registers its methods on load and ends the process for a class it cannot find. Nothing OS has
    // some of them in a second jar (com.android.server.am.NtResourceDetector, seen on a Nothing A024 with Android 17).
    static String serverJars() {
        final String extra = "/system/framework/nt-services.jar";
        return "/system/framework/services.jar" + (new java.io.File(extra).isFile() ? java.io.File.pathSeparator + extra : "");
    }

    static IBinder newDisplay() throws Throwable {
        if (android.os.Build.VERSION.SDK_INT < 34) {
            control = SurfaceControl.class;
            return (IBinder) control.getMethod("createDisplay", String.class, boolean.class).invoke(null, "fg_live", false);
        }
        ClassLoader cl = (ClassLoader) Class.forName("com.android.internal.os.ClassLoaderFactory")
                .getMethod("createClassLoader", String.class, String.class, String.class, ClassLoader.class, int.class, boolean.class, String.class)
                .invoke(null, serverJars(), null, null, ClassLoader.getSystemClassLoader(), 0, true, null);
        control = cl.loadClass("com.android.server.display.DisplayControl");
        Method lib = Runtime.class.getDeclaredMethod("loadLibrary0", Class.class, String.class);
        lib.setAccessible(true);
        lib.invoke(Runtime.getRuntime(), control, "android_servers");
        // (name, secure, optimize for power, unique id, refresh rate); a Lenovo tablet has one more switch at the end
        Method make = null;
        for (Method m : control.getMethods())
            if (m.getName().equals("createVirtualDisplay") && (make == null || m.getParameterCount() > make.getParameterCount())) make = m;
        if (make == null) throw new NoSuchMethodException("createVirtualDisplay");
        Class<?>[] kinds = make.getParameterTypes();
        Object[] values = new Object[kinds.length];
        for (int i = 0; i < kinds.length; ++i) {
            if (kinds[i] == String.class) values[i] = "fg_live";
            else if (kinds[i] == boolean.class) values[i] = false;
            else if (kinds[i] == float.class) values[i] = 0f;
            else throw new NoSuchMethodException(make.toString());
        }
        return (IBinder) make.invoke(null, values);
    }

    // A mirror made through DisplayManager is announced to all apps, and a launcher that manages several screens may
    // answer by bringing itself to the front. One made directly in SurfaceFlinger is not announced. Both end with us.
    static void mirror(Surface in) throws Throwable {
        try {
            IBinder d = newDisplay();
            if (d == null) throw new IllegalStateException("no display token");
            // the display gets a layer stack of its own, holding a live copy of the mirrored part
            if (apps != null) {
                copy = (SurfaceControl) SurfaceControl.class.getMethod("mirrorSurface", SurfaceControl.class).invoke(null, apps);
            } else {
                java.lang.reflect.Constructor<SurfaceControl> make = SurfaceControl.class.getDeclaredConstructor();
                make.setAccessible(true);
                copy = make.newInstance();
                Object wm = Class.forName("android.view.WindowManagerGlobal").getMethod("getWindowManagerService").invoke(null);
                Object ok = Class.forName("android.view.IWindowManager").getMethod("mirrorDisplay", int.class, SurfaceControl.class).invoke(wm, DISPLAY, copy);
                if (!Boolean.TRUE.equals(ok)) throw new IllegalStateException("mirrorDisplay refused");
            }
            if (copy == null || !copy.isValid()) throw new IllegalStateException("no copy");
            SurfaceControl.Builder b = new SurfaceControl.Builder().setName("fg_copy");
            SurfaceControl.Builder.class.getMethod("setContainerLayer").invoke(b);
            SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(b, "Live");
            root = b.build();
            try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
                Class<?> tc = SurfaceControl.Transaction.class;
                tc.getMethod("setLayerStack", SurfaceControl.class, int.class).invoke(t, root, STACK);
                t.reparent(copy, root).setVisibility(copy, true).setVisibility(root, true);  // the copy starts without a parent, off screen
                Rect from = new Rect(0, 0, screenW, screenH), to = new Rect(0, 0, W, H);
                tc.getMethod("setDisplaySurface", IBinder.class, Surface.class).invoke(t, d, in);
                tc.getMethod("setDisplayProjection", IBinder.class, int.class, Rect.class, Rect.class).invoke(t, d, 0, from, to);
                tc.getMethod("setDisplayLayerStack", IBinder.class, int.class).invoke(t, d, STACK);
                t.apply();
            }
            token = d;
            System.out.println("mirror: SurfaceFlinger, " + (apps != null ? "apps only" : "whole screen"));
        } catch (Throwable e) {
            Throwable c = e.getCause() != null ? e.getCause() : e;
            // Take the half-built copy away before the fallback makes its own, so the two cannot both be live.
            try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
                if (copy != null) t.reparent(copy, null);
                if (root != null) t.reparent(root, null);
                t.apply();
            } catch (Throwable ignored) {  // it was never shown
            }
            copy = root = null;
            System.out.println("mirror: DisplayManager (" + c + ")");
            vd = (VirtualDisplay) DisplayManager.class
                    .getMethod("createVirtualDisplay", String.class, int.class, int.class, int.class, Surface.class)
                    .invoke(null, "fg_live", W, H, DISPLAY, in);
        }
    }

    public static void main(String[] a) throws Throwable {
        if (a.length < 4) {
            System.out.println("usage: Live <dir> <seconds> <lead> <mode> [dump file]");
            System.exit(2);
        }
        Looper.prepareMainLooper();
        try (java.io.RandomAccessFile f = new java.io.RandomAccessFile(a[0] + "/plan.bin", "r")) {
            f.seek(8);
            W = Integer.reverseBytes(f.readInt());
            H = Integer.reverseBytes(f.readInt());
        }
        Class<?> g = Class.forName("android.hardware.display.DisplayManagerGlobal");
        Object info = g.getMethod("getDisplayInfo", int.class).invoke(g.getMethod("getInstance").invoke(null), DISPLAY);
        int w = info.getClass().getField("logicalWidth").getInt(info), h = info.getClass().getField("logicalHeight").getInt(info);
        if (Math.abs(w * (long) H - h * (long) W) > w + h) {  // another shape; the same one within a pixel is fine
            System.out.println("display is " + w + "x" + h + ", this build needs " + W + "x" + H + " (landscape)");
            System.exit(2);
        }
        screenW = w;
        screenH = h;
        if (w != W) System.out.println("working at " + W + "x" + H + " for a screen of " + w + "x" + h);
        System.load(a[0] + "/liblive.so");

        SurfaceControl.Builder b = new SurfaceControl.Builder().setName("fg_live").setBufferSize(W, H).setFormat(PixelFormat.RGBA_8888).setOpaque(true);
        SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(b, "Live");
        sc = b.build();
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
            Class<?> tc = SurfaceControl.Transaction.class;
            tc.getMethod("setLayerStack", SurfaceControl.class, int.class).invoke(t, sc, DISPLAY);
            // without this Android drops touches that pass through a layer of another app ("untrusted touch")
            tc.getMethod("setTrustedOverlay", SurfaceControl.class, boolean.class).invoke(t, sc, true);
            stretch(t, sc);
            findApps();
            // right above the apps: system bars, volume and notifications are not in the copy, so they have to stay visible
            if (apps != null) tc.getMethod("setRelativeLayer", SurfaceControl.class, SurfaceControl.class, int.class).invoke(t, sc, apps, 1);
            else {
                // Keeps it out of a mirror of the whole screen. Not used otherwise: the display driver of the Retroid Pocket Nova
                // takes a full-screen layer with this flag for its rounded-corner mask and shows black instead.
                tc.getMethod("setSkipScreenshot", SurfaceControl.class, boolean.class).invoke(t, sc, true);
                t.setLayer(sc, 0x7ffffff0);
            }
            t.setVisibility(sc, true).apply();
        }

        Surface in = open(a[0], new Surface(sc), a[2].equals("auto") ? 1 : Integer.parseInt(a[2]), a[2].equals("auto") ? 3 : Integer.parseInt(a[2]), a[3].startsWith("bypass"), a[3].endsWith("-trace") || System.getenv("FG_TRACE") != null);
        mirror(in);
        hideBar();
        if (a[3].endsWith("-watch")) {
            Thread watch = new Thread(() -> {
                java.util.Scanner lines = new java.util.Scanner(System.in, "UTF-8");
                int hudFails = 0;
                while (lines.hasNextLine()) {
                    final String[] s = lines.nextLine().split(" ");
                    try {
                        if (s[0].equals("HZ")) refresh(Double.parseDouble(s[1]));
                        else {
                            hud(s);
                            hudFails = 0;
                        }
                    } catch (Throwable e) {  // the picture matters more; one bad line must not end the window for good
                        System.out.println("frame rate window: " + (e.getCause() != null ? e.getCause() : e));
                        if (!s[0].equals("HZ") && ++hudFails >= 5) {
                            hudOff = true;
                            drawHud(null, 0, 0, 0, 0);
                        }
                    }
                }
                finish();
            });
            watch.setDaemon(true);
            watch.start();
        }
        run(Double.parseDouble(a[1]), a.length > 4 ? a[4] : null);
        if (vd != null) vd.release();
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
            if (root != null) t.reparent(copy, null).reparent(root, null);
            t.reparent(sc, null);
            if (hud != null) t.reparent(hud, null);
            if (bar != null) t.setVisibility(bar, true);
            t.apply();
        }
        if (token != null) control.getMethod(control == SurfaceControl.class ? "destroyDisplay" : "destroyVirtualDisplay", IBinder.class).invoke(null, token);
        for (Object organizer : organizers) organizer.getClass().getMethod("unregisterOrganizer").invoke(organizer);
        System.exit(0);
    }
}
