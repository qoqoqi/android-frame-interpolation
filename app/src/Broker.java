package local.fg.control;

import android.content.AttributionSource;
import android.content.ComponentName;
import android.content.pm.ProviderInfo;
import android.os.Binder;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Parcel;
import android.os.Process;
import android.os.SystemClock;
import android.system.Os;
import android.system.OsConstants;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Runs as the adb shell (uid 2000), started once per boot:
 *   CLASSPATH=<apk> app_process / --nice-name=fg_broker local.fg.control.Broker <apk>
 * Gives the app a binder and starts and stops the interpolation (Engine, ../../live/Live) in a process of its own, so a crash
 * there takes nothing else down. Only the app may call it.
 */
public class Broker extends Binder {
    static final String PKG = Which.PKG, DIR = Which.DIR;
    static final int SET = FIRST_CALL_TRANSACTION, STATUS = SET + 1, PLACE = SET + 2, REVOKE = SET + 3, LOG = SET + 4, ENGINE = SET + 5;
    static final int OFF = 0, ON = 1, GAMES = 2;

    // Everything below is used on the main thread, except what status() reads.
    final Handler main = new Handler(Looper.getMainLooper());
    final String apk;
    volatile int appUid = -1;

    // wanted
    int mode = OFF;
    String chosen = "";  // for the engine, which alone knows what it means (Choices.words)
    boolean fps, fpsSmall, hold, pinning, asking;
    final Oplus oplus = new Oplus();
    boolean refused;        // the system would not take such a request: not tried again until the user changes something
    int askedOplus;         // how often in this interpolation
    boolean toldIdle;       // its own way of lowering the rate is in the log

    /** The trial engine in use, or null for the one in the app. Main thread, but for status(). */
    volatile Pack pack;
    volatile String packFailed = "", packWhy = "";  // the one that kept stopping, by its id: not taken again until the user puts it in again
    private byte[] incoming;  // the parts that came so far; used by one call at a time (the app sends them in order)
    boolean resting;  // the last rate came while nothing was interpolated
    boolean handleSmall;
    final Rate screen = new Rate();
    final Pin pin = new Pin();  // whether the game is slow enough to want 120 Hz
    boolean pinned;
    float hz;               // what the interpolation knows
    volatile int heat;      // 0: no limit, 1: limited, 2: limit replaced
    boolean full;           // the game has as many pictures as the limited screen can show
    long broughtAt;         // when changed() last asked for 120 Hz
    int brought;            // how often it did in this interpolation
    long retryRateAt;      // back off after a display service error
    IBinder handle;         // the touch side of the frame rate window, in the app
    int handleW, handleH;   // the screen it was last shown for
    String place = "";
    List<String> games = new ArrayList<>();

    // running
    final ChildSlot<java.lang.Process> slot = new ChildSlot<>();
    String foreground = "";
    boolean moving;
    int childW, childH, away;
    final ArrayDeque<Long> crashes = new ArrayDeque<>();
    boolean gaveUp;
    boolean connecting;      // one connect() at a time, however many deaths and retries ask for it
    int connectFails;        // in a row; the retry waits longer each time
    final ArrayDeque<Object[]> tellQueue = new ArrayDeque<>();  // (child, line) for the writer thread
    boolean tellWriter;
    /** The stretch of interpolation going on, or the last one. Main thread, but for the answers of SurfaceFlinger, which are only strings. */
    volatile Session session;
    /** One question to SurfaceFlinger after the other: the numbers of one session are read before the next resets them. */
    final java.util.concurrent.ExecutorService asks = java.util.concurrent.Executors.newSingleThreadExecutor(r -> {
        final Thread t = new Thread(r, "fg-asks");
        t.setDaemon(true);
        return t;
    });
    String countsBefore = "";  // what SurfaceFlinger had counted for somebody else when the session began; used on `asks` only
    volatile String stat = "", message = "", rate = "", gpu = "";

    Broker(String apk) {
        this.apk = apk;
    }

    public static void main(String[] a) throws Throwable {
        try {
            run(a);
        } catch (Throwable e) {  // the system would write it to its own log only
            final StringBuilder b = new StringBuilder("시작 실패: ");
            for (Throwable t = e; t != null; t = t.getCause()) b.append(t == e ? "" : " ← ").append(t);
            for (Throwable t = e; t != null; t = t.getCause())
                for (StackTraceElement f : t.getStackTrace()) if (f.getClassName().startsWith("local.fg.")) b.append("\n  ").append(f.getMethodName()).append(':').append(f.getLineNumber());
            System.out.println(b);
            System.exit(1);
        }
    }

    private static void run(String[] a) throws Throwable {
        Looper.prepareMainLooper();
        if (Process.myUid() != 2000 && Process.myUid() != 0) throw new SecurityException("start this from adb");
        stopOthers();
        Broker b = new Broker(a[0]);
        b.unpack();
        try {
            if (Oplus.service() != null) b.oplus.clean();
        } catch (Throwable e) {
            System.out.println("ColorOS: " + cause(e));
        }
        if (android.os.Build.VERSION.SDK_INT >= 34) new Thread(() -> System.out.println("system display library: " + (servers(a[0])
                ? "ok" : "unusable, so no refresh rate control and a DisplayManager mirror (" + ServerJars.note + ")"))).start();
        new ProcessBuilder("/system/bin/appops", "set", PKG, "SYSTEM_ALERT_WINDOW", "allow").start().waitFor();
        Runtime.getRuntime().addShutdownHook(new Thread(() -> {
            final java.lang.Process c = b.slot.active;
            if (c != null) c.destroy();
            b.free();
        }));
        b.connect();
        b.tick();
        System.out.println("broker running, pid " + Process.myPid());
        // An error in one message or one helper thread must not end the broker: without a registration nothing would
        // bring it back, and the user would have to go to a PC again. It goes to the log, and the next message runs.
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> System.out.println("thread " + t.getName() + ": " + trace(e)));
        for (long last = 0; ; ) {
            try {
                Looper.loop();
                return;  // asked to quit
            } catch (Throwable e) {
                System.out.println("message: " + trace(e));
                final long now = SystemClock.elapsedRealtime();
                if (now - last < 100) SystemClock.sleep(1000);  // something fails over and over: do not spin
                last = now;
            }
        }
    }

    private static String trace(Throwable e) {
        final StringBuilder b = new StringBuilder(String.valueOf(e));
        for (Throwable t = e; t != null; t = t.getCause())
            for (StackTraceElement f : t.getStackTrace()) if (f.getClassName().startsWith("local.fg.")) return b.append(" at ").append(f.getMethodName()).append(':').append(f.getLineNumber()).toString();
        return b.toString();
    }

    /** Ends brokers that still run: first politely, then for good, since one that hangs is a reason to start a new one. */
    static void stopOthers() {
        final int first = signalOthers(OsConstants.SIGTERM);
        for (int i = 0; first > 0 && i < 10; ++i) {
            SystemClock.sleep(100);
            if (signalOthers(0) == 0) return;
        }
        if (first > 0) signalOthers(OsConstants.SIGKILL);
    }

    /** How many there are. */
    private static int signalOthers(int signal) {
        return signal(Which.BROKER, signal);
    }

    /** To every process of this name but ours; 0 only counts them. */
    private static int signal(String name, int signal) {
        int n = 0;
        File[] all = new File("/proc").listFiles();
        if (all == null) return 0;
        for (File f : all) {
            if (!f.getName().matches("\\d+") || Integer.parseInt(f.getName()) == Process.myPid()) continue;
            try (InputStream in = new FileInputStream(new File(f, "cmdline"))) {
                byte[] b = new byte[64];
                final int k = in.read(b);
                if (k > 0 && new String(b, 0, k, StandardCharsets.UTF_8).split("\0")[0].equals(name)) {
                    Os.kill(Integer.parseInt(f.getName()), signal);
                    ++n;
                }
            } catch (Exception ignored) {  // gone, or not ours
            }
        }
        return n;
    }

    void unpack() throws Exception {
        Os.umask(077);  // what runs as the shell is nobody else's to write
        new File(DIR).mkdirs();
        Os.chmod(DIR, 0700);
        empty(new File(DIR, "trial"));  // the app hands it over again
        try (ZipFile z = new ZipFile(apk)) {
            for (Enumeration<? extends ZipEntry> e = z.entries(); e.hasMoreElements(); ) {
                ZipEntry f = e.nextElement();
                if (!f.getName().startsWith("assets/live/")) continue;
                File to = new File(DIR, new File(f.getName()).getName());
                to.delete();
                try (InputStream in = z.getInputStream(f); OutputStream out = new FileOutputStream(to)) {
                    in.transferTo(out);
                }
            }
        }
    }

    // ---- the app ----

    // Asking for its provider starts the app process if needed and keeps it alive. When it dies we ask again.
    void connect() {
        if (connecting) return;
        connecting = true;
        try {
            Object am = Class.forName("android.app.ActivityManager").getMethod("getService").invoke(null);
            Object holder = Class.forName("android.app.IActivityManager").getMethod("getContentProviderExternal", String.class, int.class, IBinder.class, String.class)
                    .invoke(am, PKG + ".link", 0, this, Which.BROKER);
            if (holder == null) throw new IllegalStateException("the app does not answer");
            appUid = ((ProviderInfo) holder.getClass().getField("info").get(holder)).applicationInfo.uid;
            Object provider = holder.getClass().getField("provider").get(holder);
            Class<?> c = Class.forName("android.content.IContentProvider");
            ((IBinder) c.getMethod("asBinder").invoke(provider)).linkToDeath(() -> main.postDelayed(this::connect, 2000), 0);
            Bundle x = new Bundle();
            x.putBinder("broker", this);
            c.getMethod("call", AttributionSource.class, String.class, String.class, String.class, Bundle.class)
                    .invoke(provider, new AttributionSource.Builder(Process.myUid()).setPackageName("com.android.shell").build(), PKG + ".link", "broker", null, x);
            connectFails = 0;
        } catch (Throwable e) {
            System.out.println("app: " + cause(e));
            // The app may be force-stopped, in which case asking every few seconds only drains the battery.
            main.postDelayed(this::connect, Math.min(60000, 5000L << Math.min(connectFails++, 4)));
        } finally {
            connecting = false;
        }
    }

    @Override
    protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws android.os.RemoteException {
        if (code < SET || code > ENGINE) return super.onTransact(code, data, reply, flags);
        if (Binder.getCallingUid() != appUid) throw new SecurityException();
        if (code == SET) {
            final Bundle b = data.readBundle();
            main.post(() -> set(b));
        } else if (code == PLACE) {
            final String p = data.readString();
            if (p != null && p.matches("[0-9. ]{9,60}")) main.post(() -> {
                place = p;
                hud();
            });
        } else if (code == REVOKE) {
            main.post(() -> {
                try {
                    new ProcessBuilder("/system/bin/pm", "revoke", PKG, "android.permission.WRITE_SECURE_SETTINGS").start().waitFor();
                    // and the overlay permission run() allowed at the start, back to whatever the system defaults to
                    new ProcessBuilder("/system/bin/appops", "set", PKG, "SYSTEM_ALERT_WINDOW", "default").start().waitFor();
                } catch (Exception e) {
                    System.out.println("revoke: " + e);
                }
            });
        } else if (code == ENGINE) {
            reply.writeString(engine(data.readInt(), data.readInt(), data.createByteArray()));
        } else if (code == LOG) {
            reply.writeString((gpu.isEmpty() ? "" : gpu + "\n") + tail());
        } else {
            final boolean running = slot.active != null;
            Bundle b = new Bundle();
            b.putBoolean("running", running);
            b.putString("stat", running ? stat : "");
            b.putString("message", message);
            final Session s = session;
            b.putString("session", s == null ? "" : s.text(SystemClock.elapsedRealtime()));
            b.putInt("heat", running ? heat : 0);
            final Pack p = pack;
            b.putString("engine", p == null ? "" : p.name);
            b.putString("engineFailed", packFailed);
            b.putString("engineWhy", packWhy);
            reply.writeBundle(b);
        }
        return true;
    }

    /**
     * One part of a trial engine from the app, `size` bytes in all; 0: back to the one in the app. The answer to the last part
     * says what is wrong with it, or "". The app has checked it, too, but what runs as the shell is ours to check.
     */
    private synchronized String engine(int size, int from, byte[] part) {
        if (size == 0) {
            incoming = null;
            main.post(() -> {
                packFailed = packWhy = "";
                use(null);
            });
            return "";
        }
        if (size < 0 || size > Pack.MAX || part == null) return "size";
        if (from == 0) incoming = new byte[size];
        if (incoming == null || incoming.length != size || from < 0 || from > size - part.length) return "order";
        System.arraycopy(part, 0, incoming, from, part.length);
        if (from + part.length < size) return "";
        final byte[] all = incoming;
        incoming = null;
        try (ZipFile z = new ZipFile(apk); InputStream in = z.getInputStream(z.getEntry("assets/engine.cer"))) {
            final Pack p = Pack.open(all, Pack.key(in));
            main.post(() -> {
                if (!p.id.equals(packFailed)) use(p);
            });
            return "";
        } catch (Exception e) {
            System.out.println("engine: " + e.getMessage());
            return String.valueOf(e.getMessage());
        }
    }

    /** Changes the engine: the one that runs is ended, and the next start takes the new one. */
    private void use(Pack p) {
        if (p == null ? pack == null : pack != null && p.id.equals(pack.id)) return;
        pack = null;
        final File to = new File(DIR, "trial");
        empty(to);
        if (p != null) {
            to.mkdir();
            try {
                for (java.util.Map.Entry<String, byte[]> f : p.files.entrySet()) Files.write(new File(to, f.getKey()).toPath(), f.getValue());
                pack = p;
            } catch (java.io.IOException e) {  // the storage is full, as a rule
                empty(to);
                packFailed = p.id;
                packWhy = String.valueOf(e.getMessage());
            }
        }
        System.out.println("engine: " + (pack == null ? "the app's" : pack.name + " (" + pack.id + ")"));
        crashes.clear();
        gaveUp = false;
        message = "";
        kill();
    }

    /** Files only, one level: what use() wrote. A library still in use keeps its content until its process ends. */
    private static void empty(File dir) {
        final File[] all = dir.listFiles();
        if (all != null) for (File f : all) f.delete();
        dir.delete();
    }

    /** The end of our own log, for the diagnostics the user can pass on. */
    static String tail() {
        try (RandomAccessFile f = new RandomAccessFile(DIR + ".log", "r")) {
            final long from = Math.max(0, f.length() - 3000);
            final byte[] b = new byte[(int) (f.length() - from)];
            f.seek(from);
            f.readFully(b);
            final String s = new String(b, StandardCharsets.UTF_8);
            return from == 0 ? s : s.substring(s.indexOf('\n') + 1);
        } catch (java.io.IOException e) {
            return "기록을 읽지 못함: " + e.getMessage() + "\n";
        }
    }

    void set(Bundle b) {
        final String words = b.getString("chosen", "");
        final boolean restart = !words.equals(chosen) && words.matches("[A-Za-z0-9_= ]{0,4000}");
        if (restart) chosen = words;
        mode = b.getInt("mode");
        fps = b.getBoolean("fps");
        fpsSmall = b.getBoolean("fpsSmall");
        if (hold && !b.getBoolean("hold")) resetRate();
        hold = b.getBoolean("hold");
        pinning = b.getBoolean("pin", true);
        asking = b.getBoolean("oplus");
        refused = false;
        if (!asking) letGo();
        final IBinder h = b.getBinder("handle");
        if (h != handle) {
            handle = h;
            handleW = handleH = 0;
        }
        games = b.getStringArrayList("games");
        if (games == null) games = new ArrayList<>();
        gaveUp = false;  // the crash count keeps its minute: changing a setting is a retry, not a clean slate
        message = "";
        if (restart) kill();
        away = 2;  // no grace when the user changes something
        update();
        hud();
    }

    // ---- the interpolation ----

    void tick() {
        boolean again = true;
        try {
            if (!new File(apk).exists()) {
                moving = true;
                kill();
                if (slot.available()) moved();
                again = false;  // moved() ends this process; ended() calls it when the child is gone
                return;
            }
            update();
            rate();
            hud();
        } catch (Throwable e) {  // one bad second must not end the loop, or the broker with it
            System.out.println("tick: " + cause(e));
        } finally {
            if (again) main.postDelayed(this::tick, 1000);
        }
    }

    /** Whether the system display library may be loaded here (see ServerJars). The first call tries; later ones wait for that answer. */
    static boolean servers(String apk) {
        return ServerJars.check(new String[]{"/system/bin/app_process", "/", "--nice-name=fg_probe", Which.CODE + ".ServerJars"}, java.util.Map.of("CLASSPATH", apk), 10000);
    }

    // A hot device is limited to 60 Hz. Either we lift that while the interpolation runs, or it has to know. Some systems also
    // limit single games (a Lenovo tablet: Genshin Impact). At 60 Hz a 60 fps game leaves no room for new frames, so that
    // limit is lifted, too, but only once the game was seen to fill the screen.
    void rate() {
        // not before the trial in ServerJars has ended, and never where it found the library would end this process
        if (android.os.Build.VERSION.SDK_INT >= 34 && !Boolean.TRUE.equals(ServerJars.known())) return;
        if (SystemClock.elapsedRealtime() < retryRateAt) {
            free();  // retry a failed release even when rate detection is disabled
            return;
        }
        try {
            if (retryRateAt != 0) {
                screen.release();
                retryRateAt = 0;
            }
            final boolean hot = Rate.thermal() >= Rate.HOT;
            if (slot.active == null) {
                letGo();
                askedOplus = 0;
                toldIdle = false;
                screen.release();
                if (!hot) screen.cool();
                pin.reset();
                pinned = false;
                heat = 0;
                hz = 0;
                full = false;
                brought = 0;
                return;
            }
            boolean held = false, pins = false;
            final boolean tired = pin.tired(SystemClock.elapsedRealtime());
            if (tired) full = false;  // nor by the other way
            if (hold && full) held = full = screen.hold(false, pin.fell());
            else if (hold && hot) held = screen.hold(true, pin.fell());
            else if (hot) screen.release();  // the heat limit stands, also over the pin
            if (!hot && !held && pinning && pin.wanted() && !tired) pins = screen.pin(pin.fell(), pin.again());
            if (!hot && !held && !pins) screen.cool();
            if (pins != pinned) System.out.println("screen: " + (pins ? "kept at 120 Hz for a game at " : "back to its own rate, game at ") + rate);
            final boolean before = pinned && pins, fell = pin.fell();
            pinned = pins;
            final float now = screen.now();
            if (before) {
                pin.kept(now);
                if (pin.left() == 1) tooOften(SystemClock.elapsedRealtime());
            } else pin.screen(hot && !held ? 0 : now);  // held and still at 60 Hz: an app in front asks for it
            if (!fell && pin.fell()) System.out.println("screen: at " + now + " Hz with a game at " + rate + ", apps may not ask for less from now on");
            else if (pin.left() == 1 || pin.left() == 10 || pin.left() == 30) System.out.println("screen: left 120 Hz all the same, for " + pin.left() + " s, asking again (" + screen.both() + ")");
            heat = !hot ? 0 : held ? 2 : now < 61 ? 1 : 0;
            if (now > 0 && now < 61 && pin.wanted()) idle();
            ask120(now, hot && !held);
            final String[] in = rate.split(" ");
            if (hold && !held && !pins && !tired && in.length > 1 && Pin.fills(Integer.parseInt(in[1]), now)) full = true;  // from the next second on
            if (now > 0 && Math.abs(now - hz) > 1) {
                if (hz > 0) System.out.println("screen: " + hz + " -> " + now + " Hz, hot " + hot + ", held " + held + ", pinned " + pins);
                tell("HZ " + now);
                hz = now;
            }
        } catch (Throwable e) {
            System.out.println("refresh rate: " + cause(e));
            retryRateAt = SystemClock.elapsedRealtime() + 30000;
            resetRate();
        }
    }

    /** Has ColorOS keep 120 Hz for the app in front, if the user wants that. Nothing here may disturb the rest of rate(). */
    private void ask120(float now, boolean limited) {
        if (!asking || refused) return;
        try {
            if (!oplus.want(pin.wanted() && !limited ? foreground : "", now > 0 && now < 61, SystemClock.elapsedRealtime())) return;
            final int n = ++askedOplus;
            final boolean taken = oplus.taken;
            if (n > 5 && n % 30 != 0) return;
            main.postDelayed(() -> {
                try {
                    System.out.println("ColorOS: asked for 120 Hz (" + n + "), " + (taken ? "taken" : "not taken") + ", from " + now + " Hz, a second later " + screen.both());
                } catch (Throwable e) {
                    System.out.println("ColorOS: " + cause(e));
                }
            }, 1000);
        } catch (Throwable e) {
            refused = true;
            System.out.println("ColorOS: could not ask for 120 Hz: " + cause(e));
        }
    }

    private void letGo() {
        try {
            oplus.release();
        } catch (Throwable e) {
            System.out.println("ColorOS: could not take the request back: " + cause(e));
        }
    }

    /** The screen went down to 60 Hz: on ColorOS, what that system says about doing so, once. */
    private void idle() {
        if (toldIdle) return;
        toldIdle = true;
        try {
            if (Oplus.service() != null) asks.execute(() -> System.out.println("ColorOS: " + Oplus.idle(ask("/system/bin/dumpsys", "oplus_vrr_service"))));
        } catch (Throwable ignored) {  // for the diagnostics only
        }
    }

    private boolean tooOften(long t) {
        if (!pin.fallen(t)) return false;
        System.out.println("screen: falls too often, left alone for a while");
        return true;
    }

    /** The screen has just changed its rate. While it is kept at 120 Hz it is brought back at once, not at the next look. */
    void changed(float to) {
        final long t = SystemClock.elapsedRealtime();
        if (!pinned || retryRateAt != 0 || pin.tired(t) || !pin.dropped(to)) return;
        idle();
        if (tooOften(t) || t - broughtAt < 200) return;  // then rate() lets go of it
        broughtAt = t;
        try {
            if (!screen.pin(true, true)) return;
            final int n = ++brought;
            if (n > 3 && n % 50 != 0) return;
            main.postDelayed(() -> {
                try {
                    System.out.println("screen: fell to " + to + " Hz, asked for 120 Hz at once (" + n + "), now " + screen.both());
                } catch (Throwable e) {
                    System.out.println("refresh rate: " + cause(e));
                }
            }, 300);
        } catch (Throwable e) {
            System.out.println("refresh rate: " + cause(e));
            retryRateAt = t + 30000;
            resetRate();
        }
    }

    void resetRate() {
        pin.reset();
        pinned = false;
        full = false;
        heat = 0;
        hz = 0;
        rate = "";
        free();
    }

    void free() {
        letGo();
        try {
            screen.release();
        } catch (Throwable e) {
            if (retryRateAt == 0) retryRateAt = SystemClock.elapsedRealtime() + 30000;
            System.out.println("refresh rate: " + cause(e));
        }
    }

    // The frame rate window is there while the interpolation runs: the app takes the touches, the interpolation draws.
    void hud() {
        final boolean want = fps && slot.active != null;
        if (handleW != (want ? childW : 0) || handleH != (want ? childH : 0) || handleSmall != fpsSmall) {
            handleW = want ? childW : 0;
            handleH = want ? childH : 0;
            handleSmall = fpsSmall;
            place = "";
            tell("HUD off");
            if (handle != null) {
                final Parcel p = Parcel.obtain();
                try {
                    p.writeInt(handleW);
                    p.writeInt(handleH);
                    p.writeInt(fpsSmall ? 1 : 0);
                    handle.transact(want ? Handle.SHOW : Handle.HIDE, p, null, FLAG_ONEWAY);
                } catch (android.os.RemoteException e) {  // the app is gone, and its window with it
                    handle = null;
                } finally {
                    p.recycle();
                }
            }
        }
        if (want && !place.isEmpty())
            tell("HUD " + place + " " + (rate.isEmpty() ? "– – none" : rate.substring(4) + (resting ? " rest" : " on")) + (fpsSmall ? " small" : " full"));
    }

    /**
     * One line to the interpolation. Written by its own thread: if the child stops reading, the pipe fills and a
     * write here would block the main thread for good, tick and all. Lines are a second apart and supersede each
     * other, so a full queue drops the oldest.
     */
    void tell(String line) {
        final java.lang.Process c = slot.active;
        if (c == null) return;
        synchronized (tellQueue) {
            while (tellQueue.size() >= 64) tellQueue.pollFirst();
            tellQueue.addLast(new Object[]{c, line});
            if (!tellWriter) {
                tellWriter = true;
                final Thread t = new Thread(this::tellLoop, "fg-tell");
                t.setDaemon(true);
                t.start();
            }
            tellQueue.notifyAll();
        }
    }

    private void tellLoop() {
        for (; ; ) {
            final Object[] item;
            synchronized (tellQueue) {
                while (tellQueue.isEmpty()) {
                    try {
                        tellQueue.wait();
                    } catch (InterruptedException ignored) {  // nobody interrupts it; keep waiting
                    }
                }
                item = tellQueue.pollFirst();
            }
            try {
                final java.lang.Process c = (java.lang.Process) item[0];
                c.getOutputStream().write(((String) item[1] + "\n").getBytes(StandardCharsets.UTF_8));
                c.getOutputStream().flush();
            } catch (java.io.IOException | RuntimeException ignored) {  // it has just ended
            }
        }
    }

    private static final String YIELD = "정식 앱이 보간하고 있어 베타는 쉽니다. 베타를 쓰려면 정식 앱을 끄세요.";
    private long lookedAt;

    void update() {
        int w = 0, h = 0;
        boolean awake = false;
        try {
            Class<?> g = Class.forName("android.hardware.display.DisplayManagerGlobal");
            Object i = g.getMethod("getDisplayInfo", int.class).invoke(g.getMethod("getInstance").invoke(null), 0);
            w = i.getClass().getField("logicalWidth").getInt(i);
            h = i.getClass().getField("logicalHeight").getInt(i);
            awake = i.getClass().getField("state").getInt(i) == 2;  // Display.STATE_ON
        } catch (Throwable e) {
            message = "화면 정보를 읽지 못했습니다: " + cause(e);
        }
        final String pkg = awake && mode != OFF ? front() : "";
        final boolean want = awake && (mode == ON || mode == GAMES && games.contains(pkg));
        if (want && !pkg.isEmpty() && !pkg.equals(foreground)) {
            // A direct switch between selected games can keep the same screen dimensions.
            // Reuse the normal asynchronous stop path so the new game gets fresh native history.
            if (mode == GAMES && !foreground.isEmpty() && slot.active != null) kill();
            foreground = pkg;
            resetRate();
            gaveUp = false;  // as in set(): the crash window is not reset by switching games
            stat = "";
        }
        if (Which.BETA && want && (slot.active == null || SystemClock.elapsedRealtime() - lookedAt > 3000)) {
            // Two of them on one screen would interpolate each other's pictures. The ordinary app knows nothing of the beta, so the beta gives way.
            lookedAt = SystemClock.elapsedRealtime();
            final boolean other = signal("fg_live", 0) > 0;
            if (other) message = YIELD;
            else if (message.equals(YIELD)) message = "";
            if (other) {
                if (slot.active != null) kill();
                return;
            }
        }
        away = want ? 0 : away + 1;  // a game may lose the front for a moment
        if (slot.active != null && (away >= 2 || !awake || w != childW || h != childH)) kill();
        if (moving || !want || !slot.available() || gaveUp || w <= 0 || h <= 0) return;
        try {
            start(w, h);
            childW = w;
            childH = h;
        } catch (Exception e) {
            message = "시작하지 못했습니다: " + e;
            gaveUp = true;
        }
    }

    void start(int w, int h) throws Exception {
        final String dir = pack == null ? DIR : DIR + "/trial";
        ProcessBuilder p = new ProcessBuilder("/system/bin/app_process", "/", "--nice-name=" + Which.LIVE, Which.CODE + ".Engine", dir, "" + w, "" + h).redirectErrorStream(true);
        p.environment().put("CLASSPATH", pack == null ? apk : dir + "/" + Pack.ENGINE);
        p.environment().put("FG_CHOSEN", chosen);
        p.environment().put("FG_FPS", "1");
        // Waits for the trial if it still runs (it ended long before any game, as a rule).
        if (android.os.Build.VERSION.SDK_INT >= 34 && !servers(apk))
            p.environment().put("FG_NO_SERVERS", "1");
        // adb shell setprop debug.fg.log 1: every capture and the statistics go to the log, from the next start on
        // ("1,FG_NOREST": also this setting of Live, see docs/FLAGS.md)
        final String[] debug = ((String) Class.forName("android.os.SystemProperties").getMethod("get", String.class).invoke(null, "debug.fg.log")).split(",");
        final boolean log = "1".equals(debug[0]);
        if (log) p.environment().put("FG_TRACE", "1");
        for (int k = 1; log && k < debug.length; ++k) if (debug[k].matches("FG_[A-Z0-9_]+")) p.environment().put(debug[k], "1");  // Live's own switches only, never LD_PRELOAD and the like
        final java.lang.Process c = p.start();
        stat = message = rate = "";
        hz = 0;
        slot.started(c);
        began();
        new Thread(() -> {
            String last = "";
            try (BufferedReader r = new BufferedReader(new InputStreamReader(c.getInputStream()))) {
                for (String l; (l = r.readLine()) != null; ) {
                    if (log) System.out.println(l);
                    if (l.startsWith("SCREEN ")) {
                        final float to = Float.parseFloat(l.substring(7));
                        main.post(() -> {
                            if (slot.active == c) changed(to);
                        });
                        continue;
                    }
                    if (l.startsWith("window: ")) {
                        final String line = l;
                        main.post(() -> {
                            if (slot.active == c) session.window(line);
                        });
                    }
                    if (l.startsWith("GPU: ") || l.startsWith("FPS ") || l.startsWith("STAT ")) {
                        final String line = l;
                        main.post(() -> {
                            if (slot.active != c) return;
                            if (line.startsWith("GPU: ")) gpu = line;
                            else if (line.startsWith("STAT ")) {
                                stat = line;
                                session.stat(line);
                            } else {
                                resting = line.endsWith(" rest");
                                rate = line.replace(" rest", "");
                                session.rate(line);
                                pin.rate(line);
                                hud();
                            }
                        });
                    } else if (!log) System.out.println(last = l);
                    else if (l.length() > 1 && l.charAt(1) != ' ') last = l;
                }
            } catch (Exception ignored) {  // closed by kill()
            }
            int exit;
            for (;;) {
                try {
                    exit = c.waitFor();
                    break;
                } catch (InterruptedException ignored) {  // only a confirmed exit frees the slot
                }
            }
            final String why = last + " (종료 코드 " + exit + ")";
            main.post(() -> ended(c, why));
        }).start();
    }

    /** The words of a system service, or "" after ten seconds or without the right to ask. */
    static String ask(String... command) {
        try {
            final java.lang.Process p = new ProcessBuilder(command).redirectErrorStream(true).start();
            p.getOutputStream().close();
            final Thread limit = new Thread(() -> {
                SystemClock.sleep(10000);
                p.destroy();
            });
            limit.setDaemon(true);
            limit.start();
            final java.io.ByteArrayOutputStream b = new java.io.ByteArrayOutputStream();
            final byte[] part = new byte[16384];
            for (int n; (n = p.getInputStream().read(part)) > 0; ) b.write(part, 0, n);
            return b.toString("UTF-8");
        } catch (Exception e) {
            return "";
        }
    }

    /** For the diagnostics only: nothing here may stop or delay the interpolation. */
    void began() {
        final Session s = session = new Session(SystemClock.elapsedRealtime());
        try {
            final Class<?> g = Class.forName("android.hardware.display.DisplayManagerGlobal");
            final Object i = g.getMethod("getDisplayInfo", int.class).invoke(g.getMethod("getInstance").invoke(null), 0);
            final Class<?> t = i.getClass();
            final int turn = t.getField("rotation").getInt(i), w = t.getField("logicalWidth").getInt(i), h = t.getField("logicalHeight").getInt(i);
            final android.view.Display.Mode m = (android.view.Display.Mode) t.getMethod("getMode").invoke(i);
            int mounted = 0;
            try {
                mounted = t.getField("installOrientation").getInt(i);
            } catch (NoSuchFieldException ignored) {  // Android 12
            }
            s.screen = Session.screen(w, h, m.getPhysicalWidth(), m.getPhysicalHeight(), turn, mounted, m.getRefreshRate());
        } catch (Throwable e) {
            s.screen = "모름 (" + cause(e) + ")";
        }
        asks.execute(() -> {
            countsBefore = ask("/system/bin/dumpsys", "SurfaceFlinger", "--timestats", "-dump", "-maxlayers", "0");
            if (Session.counts(countsBefore, "").isEmpty()) {
                countsBefore = "";
                ask("/system/bin/dumpsys", "SurfaceFlinger", "--timestats", "-clear", "-enable");
            }
        });
        main.postDelayed(() -> {
            if (session == s && s.end == 0) asks.execute(() -> s.layers = Session.layers(ask("/system/bin/dumpsys", "SurfaceFlinger", "--hwclayers")));
        }, Session.LOOK * 1000);
    }

    void finished(String why) {
        final Session s = session;
        if (s == null || s.end != 0) return;
        s.end = SystemClock.elapsedRealtime();
        s.why = why;
        asks.execute(() -> {
            s.counts = Session.counts(ask("/system/bin/dumpsys", "SurfaceFlinger", "--timestats", "-dump", "-maxlayers", "0"), countsBefore);
            if (countsBefore.isEmpty()) ask("/system/bin/dumpsys", "SurfaceFlinger", "--timestats", "-disable", "-clear");  // as we found it: numbers left behind would look like somebody else's to the next session
        });
    }

    void ended(java.lang.Process c, String why) {
        finished(slot.active == c ? why : "");  // asked to stop: no reason to give
        if (slot.stopped(c)) {
            if (moving) moved();
            else {
                update();  // re-read current settings and dimensions after the old process exits
                hud();
            }
            return;
        }
        if (slot.active != c) return;
        slot.active = null;
        resetRate();
        final long now = SystemClock.elapsedRealtime();
        crashes.add(now);
        while (crashes.peek() < now - 60000) crashes.poll();
        gaveUp = crashes.size() >= 3;
        if (gaveUp && pack != null) {
            packWhy = why;
            packFailed = pack.id;
            use(null);  // counts from the start again, with the engine that is known to work
            message = "시험 엔진이 계속 멈춰 앱에 든 엔진으로 돌아왔습니다: " + why;
            System.out.println(message);
            return;
        }
        message = (gaveUp ? "보간이 계속 멈춰 중단했습니다: " : "보간이 멈춰 다시 시작합니다: ") + why;
        System.out.println(message);
    }

    void kill() {
        final java.lang.Process c = slot.stop();
        if (c == null) return;
        // Closing its input asks it to put the screen back and leave when the window manager is done switching
        // (Live.finish). A signal would end it at once, in the middle of the switch to the next app, and on an Odin3
        // that has left the home wallpaper detached (#30). The close gets its own thread: the tell thread may hold
        // the stream while a write is stuck, and the main thread must not wait for it.
        final Thread close = new Thread(() -> {
            try {
                c.getOutputStream().close();
            } catch (java.io.IOException ignored) {  // already gone
            }
        }, "fg-stop");
        close.setDaemon(true);
        close.start();
        main.postDelayed(() -> {
            if (c.isAlive()) c.destroy();
        }, 4000);
        main.postDelayed(() -> {
            if (c.isAlive()) c.destroyForcibly();
        }, 6000);
        resetRate();
    }

    static String front() {
        try {
            Object atm = Class.forName("android.app.ActivityTaskManager").getMethod("getService").invoke(null);
            // of the main screen, not the focused one: a device with two screens moves the focus with every touch
            List<?> all = (List<?>) Class.forName("android.app.IActivityTaskManager").getMethod("getAllRootTaskInfosOnDisplay", int.class).invoke(atm, 0);
            for (Object t : all) {  // from the top
                ComponentName n = (ComponentName) t.getClass().getField("topActivity").get(t);
                if (n != null && t.getClass().getField("visible").getBoolean(t)) return n.getPackageName();
            }
            return "";
        } catch (Throwable e) {
            System.out.println("front: " + cause(e));
            return "";
        }
    }

    // The app was updated or removed. A new version brings its own broker.
    void moved() {
        free();
        try {
            // While the system swaps the old version for the new one, it may know neither for a moment. Taking that for a
            // removal would delete our files and end the connection, so ask for a while before believing it.
            String l = null;
            for (int i = 0; i < 20; ++i) {
                java.lang.Process p = new ProcessBuilder("/system/bin/pm", "path", PKG).start();
                l = new BufferedReader(new InputStreamReader(p.getInputStream())).readLine();
                if (l != null && l.startsWith("package:") && new File(l.substring(8)).exists()) break;
                l = null;
                SystemClock.sleep(500);
            }
            if (l != null) {
                final String n = l.substring(8);
                System.out.println("updated, restarting");
                new ProcessBuilder("/system/bin/sh", "-c", "CLASSPATH=" + Starter.quoted(n) + " setsid app_process / --nice-name=" + Which.BROKER + " " + Which.CODE + ".Broker " + Starter.quoted(n)
                        + " </dev/null >>" + DIR + ".log 2>&1 &").start().waitFor();
            } else {
                empty(new File(DIR, "trial"));
                File[] all = new File(DIR).listFiles();
                if (all != null) for (File f : all) f.delete();
                new File(DIR).delete();
                new File(DIR + ".log").delete();
            }
        } catch (Exception e) {
            System.out.println("moved: " + e);
        }
        System.exit(0);
    }

    static Throwable cause(Throwable e) {
        return e.getCause() != null ? e.getCause() : e;
    }
}
