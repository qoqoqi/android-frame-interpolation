// Starts live interpolation from an adb shell process (uid 2000). No root, nothing installed, no setting changed.
// The gesture bar is hidden while it runs.
// CLASSPATH=<dir>/live.dex app_process / Live <dir> <seconds> <lead> <mode> [dump file]
//   lead: refreshes from capture to the first frame made from it, or auto (1 to 3, as low as the device keeps up with)
//   mode: interp | bypass (captured frames only); add -trace for one line per real frame,
//         or -watch to end when the standard input closes and draw what
//         it says (../app): "HUD <x> <y> <width> <height> <dp> <fps in> <fps out> [on|rest|none] [full|small]" or "HUD off",
//         "HZ <rate>".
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
            final boolean on = s.length > 8 && s[8].equals("on"), small = s.length > 9 && s[9].equals("small");
            final String text = s[6] + " " + s[7] + " " + w + "x" + h + (on ? " on" : "") + (small ? " small" : "");
            final boolean fresh = !hudText.equals(text);
            if (fresh) paint(w, h, Float.parseFloat(s[5]) * across, s[6], s[7], on, small);
            hudInside = drawHud(fresh ? hudPixels : null, hudX, hudY, w, h);
            hudText = text;
        }
        // closed right away: once a second, each left for the garbage collector held native memory until it ran
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
            if (hudLayer(t)) t.apply();
        }
    }

    // The text comes from letters drawn on a PC (tools/hud_font.py, Roboto, printable ASCII): this process has no fonts (apps
    // get theirs from the process they are forked from), and loading the system's crashed on a Nothing A024 with Android 17.
    // `small`: only the output rate, after a dot that says whether it interpolates (`on`).
    static void paint(int w, int h, float dp, String in, String out, boolean on, boolean small) throws java.io.IOException {
        if (hudPicture == null || hudPicture.getWidth() != w || hudPicture.getHeight() != h) {
            hudPicture = android.graphics.Bitmap.createBitmap(w, h, android.graphics.Bitmap.Config.ARGB_8888);
            hudPixels = java.nio.ByteBuffer.allocateDirect(w * h * 4);
        }
        picture(hudPixels, w, h, dp, in, out, on, small);
        hudPixels.rewind();
        hudPicture.copyPixelsFromBuffer(hudPixels);
        hudPixels.rewind();
    }

    static final int TEAL = 0xFF4DD0C4, GREY = 0xFFC6D3D0, DIM = 0xFF5F6B69;
    static String fontFile;  // <dir>/hudfont.bin
    static int em;
    static int[][] advance, left, top, width, height;  // [weight][letter from space on]; advance in 1/64 px
    static byte[][][] coverage;

    static void font() throws java.io.IOException {
        if (coverage != null) return;
        try (java.io.DataInputStream f = new java.io.DataInputStream(new java.io.BufferedInputStream(new java.util.zip.GZIPInputStream(new java.io.FileInputStream(fontFile))))) {
            final byte[] magic = new byte[4];
            f.readFully(magic);
            if (!new String(magic, java.nio.charset.StandardCharsets.US_ASCII).equals("FGHF") || f.readUnsignedByte() != 1) throw new java.io.IOException("not a letter file");
            final int size = f.readUnsignedShort(), weights = f.readUnsignedByte();
            final int[][] ad = new int[weights][95], l = new int[weights][95], t = new int[weights][95], w = new int[weights][95], h = new int[weights][95];
            final byte[][][] c = new byte[weights][95][];
            for (int k = 0; k < weights; ++k)
                for (int i = 0; i < 95; ++i) {
                    ad[k][i] = f.readInt();
                    l[k][i] = f.readShort();
                    t[k][i] = f.readShort();
                    w[k][i] = f.readUnsignedShort();
                    h[k][i] = f.readUnsignedShort();
                    c[k][i] = new byte[w[k][i] * h[k][i]];
                    f.readFully(c[k][i]);
                }
            em = size;
            advance = ad;
            left = l;
            top = t;
            width = w;
            height = h;
            coverage = c;
        }
    }

    static int letter(char ch) {
        return ch >= 32 && ch < 127 ? ch - 32 : '-' - 32;  // anything else, the dash of "no rate yet" too, as a hyphen
    }

    /** Pixels across, at `size` pixels to the em. */
    static float measure(String s, int weight, float size) {
        float n = 0;
        for (char ch : s.toCharArray()) n += advance[weight][letter(ch)] / 64f * size / em;
        return n;
    }

    /** Into `px`, w x h of R, G, B, A, colour times alpha. */
    static void picture(java.nio.ByteBuffer px, int w, int h, float dp, String in, String out, boolean on, boolean small) throws java.io.IOException {
        font();
        final int[] c = new int[w * h];  // A, R, G, B, colour not times alpha
        final float r = small ? h * 0.3f : Math.min(12 * dp, h / 2f);
        for (int y = 0; y < h; ++y)  // a box of 0xD90E1514, its corners smoothed with 4 x 4 samples
            for (int x = 0; x < w; ++x) {
                int inside = 16;
                if ((x < r || x + 1 > w - r) && (y < r || y + 1 > h - r)) for (int k = inside = 0; k < 16; ++k) {
                    final float sx = x + (k % 4 + 0.5f) / 4, sy = y + (k / 4 + 0.5f) / 4;
                    final float dx = Math.max(0, Math.max(r - sx, sx - (w - r))), dy = Math.max(0, Math.max(r - sy, sy - (h - r)));
                    if (dx * dx + dy * dy <= r * r) ++inside;
                }
                c[y * w + x] = 0xD9 * inside / 16 << 24 | 0x0E1514;
            }
        if (small) {
            final float size = 0.62f * h, d = 0.3f * h, gap = 0.2f * h, base = (h + 0.711f * size) / 2;  // 0.711: Roboto's cap height
            float x = (w - d - gap - measure(out, 1, size)) / 2;
            dot(c, w, h, x + d / 2, base - 0.711f * size / 2, d / 2, on ? TEAL : DIM);
            text(c, w, h, out, 1, x + d + gap, base, size, on ? TEAL : GREY);
        } else {
            final float x = text(c, w, h, out, 1, 12 * dp, 27 * dp, 25 * dp, TEAL);
            text(c, w, h, "fps", 0, x + 4 * dp, 27 * dp, 13 * dp, TEAL);
            text(c, w, h, "game " + in, 0, 12 * dp, 44 * dp, 12 * dp, GREY);
        }
        px.clear();
        for (int v : c) {
            final int a = v >>> 24;
            px.put((byte) ((v >> 16 & 255) * a / 255)).put((byte) ((v >> 8 & 255) * a / 255)).put((byte) ((v & 255) * a / 255)).put((byte) a);
        }
    }

    /** `colour` over pixel i, `k` of it covered (0 to 1). */
    static void blend(int[] c, int i, float k, int colour) {
        if (k <= 0) return;
        if (k > 1) k = 1;
        final int v = c[i];
        final float a = (v >>> 24) / 255f, out = k + a * (1 - k);
        int rgb = 0;
        for (int shift = 16; shift >= 0; shift -= 8) {
            final float mixed = ((colour >> shift & 255) * k + (v >> shift & 255) * a * (1 - k)) / out;
            rgb |= Math.min(255, Math.round(mixed)) << shift;
        }
        c[i] = Math.round(out * 255) << 24 | rgb;
    }

    static void dot(int[] c, int w, int h, float cx, float cy, float radius, int colour) {
        for (int y = (int) Math.max(0, cy - radius - 1); y < Math.min(h, cy + radius + 1); ++y)
            for (int x = (int) Math.max(0, cx - radius - 1); x < Math.min(w, cx + radius + 1); ++x) {
                int n = 0;
                for (int k = 0; k < 16; ++k) {
                    final float dx = x + (k % 4 + 0.5f) / 4 - cx, dy = y + (k / 4 + 0.5f) / 4 - cy;
                    if (dx * dx + dy * dy <= radius * radius) ++n;
                }
                blend(c, y * w + x, n / 16f, colour);
            }
    }

    /**
     * Letters standing on `base`, starting at `x`, `size` pixels to the em, each pixel the share of the drawn letter that
     * falls into it (so smaller is smoothed, not dropped). Returns where the next letter would start.
     */
    static float text(int[] c, int w, int h, String s, int weight, float x, float base, float size, int colour) {
        final float scale = size / em;
        for (char ch : s.toCharArray()) {
            final int g = letter(ch), gw = width[weight][g], gh = height[weight][g];
            final byte[] a = coverage[weight][g];
            final float ox = x + left[weight][g] * scale, oy = base + top[weight][g] * scale;
            for (int y = (int) Math.max(0, Math.floor(oy)); y < Math.min(h, Math.ceil(oy + gh * scale)); ++y) {
                final float sy0 = (y - oy) / scale, sy1 = (y + 1 - oy) / scale;
                for (int px = (int) Math.max(0, Math.floor(ox)); px < Math.min(w, Math.ceil(ox + gw * scale)); ++px) {
                    final float sx0 = (px - ox) / scale, sx1 = (px + 1 - ox) / scale;
                    float sum = 0;
                    for (int j = (int) Math.max(0, Math.floor(sy0)); j < Math.min(gh, Math.ceil(sy1)); ++j) {
                        final float wy = Math.min(sy1, j + 1) - Math.max(sy0, j);
                        for (int i = (int) Math.max(0, Math.floor(sx0)); i < Math.min(gw, Math.ceil(sx1)); ++i)
                            sum += (a[j * gw + i] & 255) * wy * (Math.min(sx1, i + 1) - Math.max(sx0, i));
                    }
                    blend(c, y * w + px, sum / 255f * scale * scale, colour);
                }
            }
            x += advance[weight][g] / 64f * scale;
        }
        return x;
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

    static IBinder newDisplay() throws Throwable {
        if (android.os.Build.VERSION.SDK_INT < 34) {
            control = SurfaceControl.class;
            return (IBinder) control.getMethod("createDisplay", String.class, boolean.class).invoke(null, "fg_live", false);
        }
        // the broker tried it in a process of its own (local.fg.control.ServerJars): where that died, so would we
        if (System.getenv("FG_NO_SERVERS") != null) throw new IllegalStateException("system display library unusable here");
        control = local.fg.control.ServerJars.load();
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
        fontFile = a[0] + "/hudfont.bin";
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
