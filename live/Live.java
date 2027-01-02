// Starts live interpolation from an adb shell process (uid 2000). No root, nothing installed, no setting changed.
// The gesture bar is hidden while it runs.
// CLASSPATH=<dir>/live.dex app_process / Live <dir> <seconds> <lead> <mode> [dump file]
//   lead: refreshes from capture to the first frame made from it, or auto (1 to 3, as low as the device keeps up with)
//   mode: interp | bypass (captured frames only); add -trace for one line per real frame,
//         or -watch to end when the standard input closes and draw what
//         it says (../app): "HUD <x> <y> <width> <height> <dp> <fps in> <fps out> [on|rest|none] [full|small]" or "HUD off",
//         "HZ <rate>".
// Environment: the switches in docs/FLAGS.md.
// FG_TAP=<package> (AYN and Retroid devices, started through the maker's root service, with the tap of ../root loaded): the
// app's own buffers instead of a copy of the screen. Whoever started us uses the copy when that does not work. Exit codes:
// 4 no tap or no picture to follow, 5 the buffers have another size than the plan ("tell buffers WxH"), 6 a secure window came up, 7 the app is gone.
// Ends by itself. The overlay and the mirror belong to this process and vanish with it, also if it is killed.
// The overlay is above all apps but takes no input: touch and buttons still reach the game.

import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.os.IBinder;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Surface;
import android.view.SurfaceControl;

import java.lang.reflect.Method;

import local.fg.control.Npu;

public class Live {
    static final int DISPLAY = 0;
    static int W, H;  // the size the plan was built for
    static int intoW, intoH;  // the size of the mirror: ours, or the one the NPU works at
    static int gridW, gridH;  // the pixels the frame rate window is measured in: ours, or with the tap those of the screen
    static int screenW, screenH;  // that of the screen: the same, or larger, and then the display hardware draws our picture larger

    static native Surface open(String dir, Surface out, int low, int high, boolean bypass, boolean trace);

    static native void run(double seconds, String dump);

    static native boolean drawHud(java.nio.ByteBuffer px, int x, int y, int w, int h);  // in our own picture; false: too large

    // Before open(). `layer`: the one to follow, or 0: the one that shows the buffer with this id. False: no tap.
    static native boolean tap(int uid, boolean checked, long buffer, int layer, boolean standing);

    static native boolean tapSilent();  // no picture has come for a while, though some had
    static native boolean tapOurs(long buffer, int layer);  // what the screen shows is one we had
    static native boolean tapShown(long buffer);  // the main screen shows this one now; true: its layer is known

    static native void refresh(double hz);  // the screen runs at another rate now

    static native void turned(int way);  // libfgnpu.so only: how the panel stands under the picture, 1 or 2 (../npu/dsp/share.h), or 3: both stand upright

    static volatile Spot spot;  // where the app's picture is, with the tap; null: the screen is copied

    static String sh(String... c) throws Exception {
        final Process p = new ProcessBuilder(c).redirectErrorStream(true).start();
        p.getOutputStream().close();
        try (java.util.Scanner s = new java.util.Scanner(p.getInputStream(), "UTF-8").useDelimiter("\\A")) {
            return s.hasNext() ? s.next() : "";
        } finally {
            p.destroy();
        }
    }

    // What the window manager says about the windows of one app, asked here and not through dumpsys: a new process and the
    // list of all windows every 2 s made the screen miss a refresh each time (the Duo).
    static String windows(String pkg) throws Exception {
        final IBinder w = (IBinder) Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, "window");
        final android.os.ParcelFileDescriptor[] pipe = android.os.ParcelFileDescriptor.createPipe();
        try (java.util.Scanner s = new java.util.Scanner(new android.os.ParcelFileDescriptor.AutoCloseInputStream(pipe[0]), "UTF-8").useDelimiter("\\A")) {
            try {
                w.dumpAsync(pipe[1].getFileDescriptor(), new String[]{pkg});
            } finally {
                pipe[1].close();
            }
            return s.hasNext() ? s.next() : "";
        }
    }

    static int uidOf(String pkg) throws Exception {
        for (String l : sh("cmd", "package", "list", "packages", "-U", pkg).split("\n")) {
            final String[] w = l.trim().split(" ");  // package:org.skull.rf uid:10127
            if (w.length == 2 && w[0].equals("package:" + pkg) && w[1].matches("uid:[0-9]+")) return Integer.parseInt(w[1].substring(4));
        }
        throw new IllegalStateException("no package " + pkg);
    }

    // An app comes to the front before it has drawn anything, a game that loads for a while well before.
    static Spot firstSpot(String pkg) throws Exception {
        for (final long end = SystemClock.elapsedRealtime() + 3000; ; Thread.sleep(200)) {
            try {
                return Spot.find(sh("dumpsys", "SurfaceFlinger"), pkg);
            } catch (RuntimeException e) {  // also a list that was cut off while the screen turns
                if (SystemClock.elapsedRealtime() > end) throw e;
            }
        }
    }

    // SurfaceFlinger's list holds up the screen, but this is only asked while the game draws nothing.
    private static boolean moved(String pkg) {
        try {
            return Spot.moved(sh("dumpsys", "SurfaceFlinger"), pkg, Live::tapOurs) && tapSilent();
        } catch (Exception e) {  // not on the screen now
            return false;
        }
    }

    // True: the tap brings the pictures. The window manager is asked for secure windows every 2 s from then on.
    static boolean tapOn(String pkg) {
        try {
            final Spot s = firstSpot(pkg);
            if (!Spot.noSecureWindow(sh("dumpsys", "window", "windows"), pkg)) throw new IllegalStateException(pkg + " shows a secure window");
            // A game may draw its pictures for the panel as it is built (portrait on the Duo) and let the screen show them
            // turned without work. Then the overlay gets the same pictures, with the window turned the other way.
            if (!tap(uidOf(pkg), true, s.buffer, s.layer, (W < H) != (screenW < screenH))) return false;
            spot = s;
        } catch (Exception e) {
            System.out.println("tap: " + e.getMessage());
            return false;
        }
        System.out.println("tap: picture at " + spot.x + "," + spot.y + ", scaled " + spot.across + " x " + spot.down);
        // Not SurfaceFlinger: its list takes long to write and holds up the screen.
        final Thread secure = new Thread(() -> {
            for (int unsure = 0; ; ) {
                String why = "tap: " + pkg + " shows a secure window";
                try {
                    Thread.sleep(unsure > 0 ? 300 : 2000);
                    if (Spot.noSecureWindow(windows(pkg), pkg)) {
                        unsure = 0;
                        if (tapSilent() && moved(pkg)) {
                            System.out.println("tap: the game draws into another layer now");
                            System.exit(7);  // no failure: started again at once, on that layer
                        }
                        continue;
                    }
                } catch (Exception e) {  // no answer, or the app is just changing its window: if it stays so, the same as a secure one
                    if (++unsure < 4) continue;
                    // The named dump may say no match even when the game still has a window. Only skip the
                    // retry budget for a departure confirmed by an ordinary window list. Ask once, with a short
                    // dumpsys deadline; an error, a partial list or a still-present window means fall back.
                    if (Spot.confirmedGone(e, pkg, () -> sh("dumpsys", "-t", "1", "window", "windows"))) {
                        System.out.println("tap: " + e.getMessage());
                        System.exit(7);
                    }
                    why = "tap: cannot look for secure windows: " + e;
                }
                System.out.println(why);
                System.exit(6);
            }
        });
        secure.setDaemon(true);
        secure.start();
        return true;
    }

    // An app that is just opening moves over the screen and gets new buffers on the way. So its place and buffer are read again
    // until nothing has changed for a second, and never for much longer: the list holds up the screen (see above).
    static void settle(String pkg) {
        final Thread t = new Thread(() -> {
            final long start = SystemClock.elapsedRealtime();
            long end = start + 5000;  // later while it still moves: it may just have been opened again
            for (int same = 0; same < 5 && SystemClock.elapsedRealtime() < end; ) {
                try {
                    Thread.sleep(200);
                    final Spot s = Spot.under(sh("dumpsys", "SurfaceFlinger"), pkg);
                    final boolean found = tapShown(s.buffer);
                    if (!s.samePlace(spot)) {
                        same = 0;
                        end = Math.min(start + 15000, Math.max(end, SystemClock.elapsedRealtime() + 2000));
                        spot = s;
                        try (SurfaceControl.Transaction move = new SurfaceControl.Transaction()) {
                            move.setPosition(sc, s.x, s.y).setScale(sc, s.across, s.down).apply();
                        }
                        System.out.println("tap: picture now at " + s.x + "," + s.y + ", scaled " + s.across + " x " + s.down);
                    } else if (found) ++same;
                } catch (Exception e) {  // not on the screen for a moment
                    same = 0;
                }
            }
        });
        t.setDaemon(true);
        t.start();
    }

    static int way(Object info) throws Exception {
        if (screenW < screenH) return 3;
        return info.getClass().getField("rotation").getInt(info) == 3 ? 2 : 1;
    }

    // The NPU turns its pictures for the panel: which way may change while it runs. Between upright and lying the broker starts us again for the mirror, and here we end for the tap.
    static void followTurns(Class<?> g) {
        final Thread t = new Thread(() -> {
            for (int was = 0; ; ) try {
                Thread.sleep(200);
                final Object i = g.getMethod("getDisplayInfo", int.class).invoke(g.getMethod("getInstance").invoke(null), DISPLAY);
                if (i.getClass().getField("logicalWidth").getInt(i) < i.getClass().getField("logicalHeight").getInt(i) != screenW < screenH) {
                    if (spot == null) continue;
                    System.out.println("npu: the screen was turned");
                    System.exit(7);  // started again
                }
                final int now = way(i);
                if (now != was) turned(was = now);
            } catch (Exception e) {  // the next look may work
            }
        });
        t.setDaemon(true);
        t.start();
    }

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
            if (System.getenv("FG_NOAREA") != null) throw new IllegalStateException("switched off");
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
    static volatile boolean onNpu;  // this program interpolates with the NPU: the frame window is violet then instead of teal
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
            final float across = gridW / (float) screenW, down = gridH / (float) screenH;
            final int w = Math.max(1, Math.round(Integer.parseInt(s[3]) * across)), h = Math.max(1, Math.round(Integer.parseInt(s[4]) * down));
            hudX = Math.round(Float.parseFloat(s[1]) * across);
            hudY = Math.round(Float.parseFloat(s[2]) * down);
            if (guarded) s[6] = s[7] = "–";  // what is counted then are pictures nobody sees
            final boolean on = s.length > 8 && s[8].equals("on") && !guarded, small = s.length > 9 && s[9].equals("small");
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

    // The text is drawn in dots of our own: this process has no fonts (apps get theirs from the process they are forked from),
    // and loading the system's crashed on a Nothing A024 with Android 17. `small`: only the output rate and whether it
    // interpolates (`on`), as a dot in front of it.
    static void paint(int w, int h, float dp, String in, String out, boolean on, boolean small) {
        if (hudPicture == null || hudPicture.getWidth() != w || hudPicture.getHeight() != h) {
            hudPicture = android.graphics.Bitmap.createBitmap(w, h, android.graphics.Bitmap.Config.ARGB_8888);
            hudPixels = java.nio.ByteBuffer.allocateDirect(w * h * 4);
        }
        picture(hudPixels, w, h, dp, in, out, on, small);
        hudPixels.rewind();
        hudPicture.copyPixelsFromBuffer(hudPixels);
        hudPixels.rewind();
    }

    static final int TEAL = 0xFF4DD0C4, VIOLET = 0xFFB79CFF, GREY = 0xFFC6D3D0, DIM = 0xFF5F6B69;
    static final String CHARS = "0123456789-fps\uc6d0\ubcf8\u2022";  // ..., 원, 본, a dot
    static final String[][] GLYPHS = {
            {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}, {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."},
            {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}, {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."},
            {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}, {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."},
            {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}, {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."},
            {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}, {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."},
            {".....", ".....", ".....", ".###.", ".....", ".....", "....."},
            {"..##", ".#..", ".#..", "###.", ".#..", ".#..", ".#.."},
            {".....", ".....", "####.", "#...#", "####.", "#....", "#...."},
            {".....", ".....", ".####", "#....", ".###.", "....#", "####."},
            {"..##...#", ".#..#..#", ".#..#.##", "..##...#", "######.#", "...#...#", "#.......", "#.......", "#######."},
            {".#....#.", ".######.", ".#....#.", ".######.", "....#...", "########", "#.......", "#.......", "#######."},
            {".....", ".###.", "#####", "#####", "#####", ".###.", "....."}};

    /** Into `px`, w x h of R, G, B, A, colour times alpha. */
    static void picture(java.nio.ByteBuffer px, int w, int h, float dp, String in, String out, boolean on, boolean small) {
        final int[] c = new int[w * h];
        final int lit = onNpu ? VIOLET : TEAL;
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
            final String n = " " + out;
            final int cell = Math.max(1, Math.min(h / 11, w / (width("\u2022" + n) + 3)));
            final int x = (w - (width("\u2022" + n) - 1) * cell) / 2, base = (h + 7 * cell) / 2;
            text(c, w, h, n, text(c, w, h, "\u2022", x, base, cell, on ? lit : DIM), base, cell, on ? lit : GREY);
        } else {
            // whole pixels to a dot, never larger than meant, and the second line clear of the first however they round
            final int big = Math.max(1, (int) (2.5f * dp)), less = Math.max(1, (int) (1.4f * dp)), left = Math.round(12 * dp);
            final int first = Math.round(27 * dp), second = Math.max(Math.round(44 * dp), first + 1 + 9 * less);
            final int x = text(c, w, h, out, left, first, big, lit);
            text(c, w, h, "fps", x + Math.round(2 * dp), first, less, lit);
            text(c, w, h, "\uc6d0\ubcf8 " + in, left, second, less, GREY);
        }
        px.clear();
        for (int v : c) {
            final int a = v >>> 24;
            px.put((byte) ((v >> 16 & 255) * a / 255)).put((byte) ((v >> 8 & 255) * a / 255)).put((byte) ((v & 255) * a / 255)).put((byte) a);
        }
    }

    /** Cells across, with one after the last letter. */
    static int width(String s) {
        int n = 0;
        for (char ch : s.toCharArray()) n += ch == ' ' ? 3 : GLYPHS[glyph(ch)][0].length() + 1;
        return n;
    }

    static int glyph(char ch) {
        final int k = CHARS.indexOf(ch);
        return k >= 0 ? k : CHARS.indexOf('-');  // also the dash of "no rate yet"
    }

    /** Letters standing on `base`, `cell` pixels to a dot. Returns where the next one would start. */
    static int text(int[] c, int w, int h, String s, int x, int base, int cell, int colour) {
        for (char ch : s.toCharArray()) {
            if (ch == ' ') {
                x += 3 * cell;
                continue;
            }
            final String[] g = GLYPHS[glyph(ch)];
            final int top = base - g.length * cell;
            for (int gy = 0; gy < g.length; ++gy)
                for (int gx = 0; gx < g[gy].length(); ++gx) {
                    if (g[gy].charAt(gx) != '#') continue;
                    for (int y = Math.max(0, top + gy * cell); y < Math.min(h, top + (gy + 1) * cell); ++y)
                        for (int i = Math.max(0, x + gx * cell); i < Math.min(w, x + (gx + 1) * cell); ++i) c[y * w + i] = colour;
                }
            x += (g[0].length() + 1) * cell;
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
                t.setPosition(hud, hudX * (screenW / (float) gridW), hudY * (screenH / (float) gridH));
                any = true;
            }
        }
        if (hud != null) t.setVisibility(hud, show);
        hudVisible = show;
        return any && hud != null;
    }

    // A window that may not be captured (a browser's secret mode, a banking app) is black in the mirror, and our picture would cover
    // it with that. The system says so with every screenshot: a tiny one of the same layers is taken now and then, only for that
    // answer. While there is one we stay out of the way. The protection itself is respected: no such window is interpolated.
    static volatile boolean guarded;
    static boolean overlayWanted = true, mirrorWanted = true;

    static void guard() {
        final long every = System.getenv("FG_GUARD") != null ? Long.parseLong(System.getenv("FG_GUARD")) : 400;
        final SurfaceControl what = apps != null ? apps : copy;
        if (every <= 0 || what == null) return;
        final Thread t = new Thread(() -> {
            try {
                final Class<?> capture = android.os.Build.VERSION.SDK_INT >= 34 ? Class.forName("android.window.ScreenCapture") : SurfaceControl.class;
                final Class<?> args = Class.forName(capture.getName() + "$LayerCaptureArgs"), builder = Class.forName(args.getName() + "$Builder");
                final Object b = builder.getConstructor(SurfaceControl.class).newInstance(what);
                builder.getMethod("setSourceCrop", Rect.class).invoke(b, new Rect(0, 0, screenW, screenH));
                builder.getMethod("setFrameScale", float.class).invoke(b, 32f / screenW);
                final Object ask = builder.getMethod("build").invoke(b);
                final Method take = capture.getMethod("captureLayers", args);
                for (int fails = 0; fails < 5 && !stopping; Thread.sleep(every)) {
                    final Object shot = take.invoke(null, ask);
                    if (shot == null) {  // also while the screen turns
                        ++fails;
                        continue;
                    }
                    fails = 0;
                    final boolean now = (Boolean) shot.getClass().getMethod("containsSecureLayers").invoke(shot);
                    ((android.hardware.HardwareBuffer) shot.getClass().getMethod("getHardwareBuffer").invoke(shot)).close();
                    if (now != guarded) {
                        synchronized (Live.class) {
                            guarded = now;
                            layers(overlayWanted, mirrorWanted);
                        }
                        System.out.println(now ? "protected window: out of the way" : "protected window gone");
                    }
                }
                if (!stopping) throw new IllegalStateException("no answer");
            } catch (Throwable e) {
                System.out.println("protected windows are not noticed (" + (e.getCause() != null ? e.getCause() : e) + ")");
                synchronized (Live.class) {
                    if (guarded) {
                        guarded = false;
                        layers(overlayWanted, mirrorWanted);
                    }
                }
            }
        }, "fg-guard");
        t.setDaemon(true);
        t.start();
    }

    // Called by run(): with nothing to interpolate the overlay goes away, and the mirror most of the time.
    static synchronized void layers(boolean overlay, boolean mirror) {
        if (stopping) return;  // finish() has put the screen back; the frames still in flight must not show it again
        overlayWanted = overlay;
        mirrorWanted = mirror;
        overlayShown = overlay && !guarded;
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction().setVisibility(sc, overlayShown)) {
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
        if (gridW == screenW && gridH == screenH) return;
        SurfaceControl.Transaction.class.getMethod("setMatrix", SurfaceControl.class, float.class, float.class, float.class, float.class)
                .invoke(t, s, screenW / (float) gridW, 0f, 0f, screenH / (float) gridH);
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
                Rect from = new Rect(0, 0, screenW, screenH), to = new Rect(0, 0, intoW, intoH);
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
            // The mirrors above, and this one since Android 14, copy the windows only, and our picture is none. An older one copies
            // the whole layer stack, so our picture has to be kept out of it. Nowhere else: display drivers of Qualcomm take
            // a full-screen layer with this flag for the rounded-corner mask and show black instead (seen on the Retroid Pocket Nova).
            if (android.os.Build.VERSION.SDK_INT < 34) {
                try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
                    SurfaceControl.Transaction.class.getMethod("setSkipScreenshot", SurfaceControl.class, boolean.class).invoke(t, sc, true);
                    t.apply();
                }
            }
            vd = (VirtualDisplay) DisplayManager.class
                    .getMethod("createVirtualDisplay", String.class, int.class, int.class, int.class, Surface.class)
                    .invoke(null, "fg_live", intoW, intoH, DISPLAY, in);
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
        screenW = w;
        screenH = h;
        boolean npu = System.getenv("FG_NPU") != null;  // the broker wants the NPU (local.fg.control.Features), and Engine has nothing against it
        if (npu) {
            final String unfit = Npu.unfit(W, H, w, h, info.getClass().getField("rotation").getInt(info), android.os.Build.VERSION.SDK_INT, new java.io.File(a[0], "libfgnpu.so").exists() && new java.io.File(a[0], "libfgnpu_skel.so").exists());
            npu = unfit.isEmpty();
            System.out.println("tell npu " + (npu ? "on" : unfit));
        }
        onNpu = npu;
        final int[] into = npu ? Npu.work(w, h) : new int[]{W, H};
        intoW = into[0];
        intoH = into[1];
        System.load(a[0] + (npu ? "/libfgnpu.so" : "/liblive.so"));
        final String tapApp = System.getenv("FG_TAP");
        final boolean tapped = tapApp != null && tapOn(tapApp);
        if (tapApp != null && !tapped) System.exit(4);
        if (!tapped && Math.abs(w * (long) H - h * (long) W) > w + h) {  // another shape; the same one within a pixel is fine
            System.out.println("display is " + w + "x" + h + ", this build needs " + W + "x" + H + " (landscape)");
            System.exit(2);
        }
        gridW = tapped ? w : W;
        gridH = tapped ? h : H;
        if (!tapped && w != W) System.out.println("working at " + W + "x" + H + " for a screen of " + w + "x" + h);
        final boolean standing = tapped && (W < H) != (w < h);

        SurfaceControl.Builder b = new SurfaceControl.Builder().setName("fg_live").setBufferSize(standing ? H : W, standing ? W : H).setFormat(PixelFormat.RGBA_8888).setOpaque(true);
        SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(b, "Live");
        sc = b.build();
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
            Class<?> tc = SurfaceControl.Transaction.class;
            tc.getMethod("setLayerStack", SurfaceControl.class, int.class).invoke(t, sc, DISPLAY);
            // without this Android drops touches that pass through a layer of another app ("untrusted touch")
            tc.getMethod("setTrustedOverlay", SurfaceControl.class, boolean.class).invoke(t, sc, true);
            if (tapped) t.setPosition(sc, spot.x, spot.y).setScale(sc, spot.across, spot.down);
            else stretch(t, sc);
            findApps();
            // right above the apps: system bars, volume and notifications are not in the copy, so they have to stay visible
            if (apps != null) tc.getMethod("setRelativeLayer", SurfaceControl.class, SurfaceControl.class, int.class).invoke(t, sc, apps, 1);
            else t.setLayer(sc, 0x7ffffff0);
            t.setVisibility(sc, true).apply();
        }
        if (tapped) settle(tapApp);
        if (npu) {
            turned(way(info));
            followTurns(g);
        }

        Surface in = open(a[0], new Surface(sc), a[2].equals("auto") ? 1 : Integer.parseInt(a[2]), a[2].equals("auto") ? 3 : Integer.parseInt(a[2]), a[3].startsWith("bypass"), a[3].endsWith("-trace") || System.getenv("FG_TRACE") != null);
        if (in != null) mirror(in);  // null: the tap brings the pictures
        hideBar();
        guard();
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
