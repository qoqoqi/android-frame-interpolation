package local.fg.control;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import android.os.SystemClock;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** The app's settings and its connection to the broker. */
final class Link {
    static SharedPreferences prefs;
    private static Context app;
    private static volatile IBinder broker;
    private static volatile int shortLives;
    private static Handle handle;
    // Settings go to the broker in order, but never on the caller's thread: a hung broker must not freeze the UI.
    private static final ExecutorService SEND = Executors.newSingleThreadExecutor(r -> {
        final Thread t = new Thread(r, "fg-send");
        t.setDaemon(true);
        return t;
    });
    private static volatile Bundle lastStatus;
    private static volatile long lastStatusAt;
    private static boolean statusBusy;  // guarded by Link.class
    private static volatile boolean revokeSent;
    private static volatile long lastRevokeAt;

    static void init(Context c) {
        app = c.getApplicationContext();
        handle = new Handle(app);
        prefs = c.getSharedPreferences("settings", Context.MODE_PRIVATE);
    }

    static void connected(IBinder b) {
        try {
            final long since = SystemClock.elapsedRealtime();
            b.linkToDeath(() -> {
                if (broker != b) return;
                broker = null;
                handle.gone();
                // it ends right after every start: stop trying until the user asks for it or the app starts anew
                Starter.ended(SystemClock.elapsedRealtime() - since);
                final boolean giveUp;
                synchronized (Link.class) {
                    shortLives = SystemClock.elapsedRealtime() - since < 60000 ? shortLives + 1 : 0;
                    giveUp = shortLives >= 3;
                }
                if (giveUp) {
                    Starter.problem = "연결 프로그램이 계속 멈춰 자동 연결을 중단했습니다.";
                    Starter.note(Starter.problem);
                    return;
                }
                Starter.schedule(app);
                // the system holds jobs back while the device is hot, so do not only wait for that one
                if (Starter.enrolled() && auto()) new Thread(() -> Starter.start(app)).start();
            }, 0);
            broker = b;
            Starter.problem = "";  // whoever started it, also a PC
            send();
            tidy(app);
        } catch (RemoteException ignored) {  // already gone
        }
    }

    /** The user asked for it: earlier ends of the broker no longer count. */
    static void again() {
        synchronized (Link.class) {
            shortLives = 0;
        }
    }

    static boolean alive() {
        return broker != null;
    }

    static int mode() {
        return prefs.getInt("mode", Broker.OFF);
    }

    static void mode(int m) {
        SharedPreferences.Editor e = prefs.edit().putInt("mode", m);
        if (m != Broker.OFF) e.putInt("last", m);
        e.apply();
        send();
    }

    /** The mode the quick settings tile turns on. */
    static int lastMode() {
        return prefs.getInt("last", Broker.ON);
    }

    /** Connect by itself when there is Wi-Fi. */
    static boolean auto() {
        return prefs.getBoolean("auto", true);
    }

    static boolean stable() {
        return prefs.getBoolean("stable", false);
    }

    static boolean lowLatency() {
        return prefs.getBoolean("lowLatency", false);
    }

    static boolean marks() {
        return prefs.getBoolean("marks", false);
    }

    /** Keep 120 Hz when the device is hot. */
    static boolean hold() {
        return prefs.getBoolean("hold", true);
    }

    /** Search the motion at a lower size: less work for the GPU. */
    static boolean even() {
        return prefs.getBoolean("even", true);
    }

    static boolean hud() {
        return prefs.getBoolean("hud", false);
    }

    static boolean light() {
        return prefs.getBoolean("light", false);
    }

    static boolean fps() {
        return prefs.getBoolean("fps", true);
    }

    /** Hide the gesture bar while interpolating (it costs the display a refresh). Off for screens that misbehave (#30). */
    static boolean bar() {
        return prefs.getBoolean("bar", true);
    }

    static void set(String key, boolean v) {
        SharedPreferences.Editor editor = prefs.edit().putBoolean(key, v);
        if (v && key.equals("stable")) editor.putBoolean("lowLatency", false);
        if (v && key.equals("lowLatency")) editor.putBoolean("stable", false);
        editor.apply();
        send();
    }

    static Set<String> games() {
        return new HashSet<>(prefs.getStringSet("games", new HashSet<>()));
    }

    static void games(Set<String> g) {
        prefs.edit().putStringSet("games", new HashSet<>(g)).apply();
        send();
    }

    static void send() {
        Bundle b = new Bundle();
        b.putInt("mode", mode());
        b.putString("lead", stable() ? "3" : lowLatency() ? "low" : "auto");
        b.putBoolean("marks", marks());
        b.putBoolean("fps", fps());
        b.putBoolean("hold", hold());
        b.putBoolean("hud", hud());
        b.putBoolean("light", light());
        b.putBoolean("even", even());
        b.putBoolean("bar", bar());
        b.putBinder("handle", handle);
        b.putStringArrayList("games", new ArrayList<>(games()));
        SEND.execute(() -> call(Broker.SET, b));
    }

    /** The registration was taken back: remember that the permissions still have to go, even if no broker is running. */
    static void markRevoke() {
        revokeSent = false;
        lastRevokeAt = 0;
        prefs.edit().putBoolean("revokePending", true).commit();
    }

    /**
     * Without a registration the app has no use for the permissions that came with it. Only the broker can take them
     * away, so this asks whenever one is there until the secure-settings permission is actually gone (the overlay
     * permission goes in the same breath). Asking is throttled: a permission the user granted by hand in Settings
     * would otherwise be chased every second.
     */
    static void tidy(Context c) {
        if (Starter.busy || Starter.enrolled()) return;
        final boolean pending = prefs.getBoolean("revokePending", false);
        if (!pending && !Starter.allowed(c)) return;
        if (pending && revokeSent && !Starter.allowed(c)) {
            prefs.edit().remove("revokePending").apply();
            revokeSent = false;
            return;
        }
        if (broker == null || SystemClock.elapsedRealtime() - lastRevokeAt < 30000) return;
        lastRevokeAt = SystemClock.elapsedRealtime();
        if (call(Broker.REVOKE, null) != null) revokeSent = true;
    }

    /** Where the frame rate window is now. */
    static void place(String p) {
        final IBinder b = broker;
        if (b == null) return;
        final Parcel d = Parcel.obtain();
        try {
            d.writeString(p);
            b.transact(Broker.PLACE, d, null, IBinder.FLAG_ONEWAY);
        } catch (RemoteException ignored) {  // its end is dealt with elsewhere
        } finally {
            d.recycle();
        }
    }

    /** Null without a broker. Blocks; for background threads. */
    static Bundle status() {
        return call(Broker.STATUS, null);
    }

    /**
     * The last status fetched, for the UI: fetching happens on a background thread (a hung broker would otherwise
     * freeze the screen, as a binder call has no timeout), and `done` runs on the main thread when a fresh one lands.
     */
    static Bundle statusCached(Runnable done) {
        final long now = SystemClock.elapsedRealtime();
        synchronized (Link.class) {
            if (statusBusy || now - lastStatusAt < 700) return lastStatus;
            statusBusy = true;
            lastStatusAt = now;
        }
        new Thread(() -> {
            tidy(app);
            lastStatus = status();
            synchronized (Link.class) {
                statusBusy = false;
            }
            if (done != null && app != null) app.getMainExecutor().execute(done);
        }, "fg-status").start();
        return lastStatus;
    }

    /** What the broker wrote down last, or "". */
    static String log() {
        final IBinder b = broker;
        if (b == null) return "";
        final Parcel d = Parcel.obtain(), r = Parcel.obtain();
        try {
            final String s = b.transact(Broker.LOG, d, r, 0) ? r.readString() : null;
            return s == null ? "" : s;
        } catch (RemoteException e) {  // its end is dealt with elsewhere
            return "";
        } finally {
            d.recycle();
            r.recycle();
        }
    }

    private static Bundle call(int code, Bundle in) {
        final IBinder b = broker;
        if (b == null) return null;
        Parcel d = Parcel.obtain(), r = Parcel.obtain();
        try {
            if (in != null) d.writeBundle(in);
            if (!b.transact(code, d, r, 0)) return null;
            return code == Broker.STATUS ? r.readBundle(Link.class.getClassLoader()) : new Bundle();  // non-null: it got there
        } catch (RemoteException e) {
            // Not forgotten here: when it has ended, the death recipient in connected() does that and connects again. It
            // skips a broker that is not ours any more, so forgetting it first would leave the app without a connection.
            return null;
        } finally {
            d.recycle();
            r.recycle();
        }
    }

    /** A number out of the broker's last STAT line, or NaN. */
    static double number(String stat, String key) {
        final int i = stat.indexOf(" " + key + "=");
        if (i < 0) return Double.NaN;
        final int s = i + key.length() + 2;
        int e = s;
        while (e < stat.length() && "0123456789.-".indexOf(stat.charAt(e)) >= 0) ++e;
        try {
            return Double.parseDouble(stat.substring(s, e));
        } catch (NumberFormatException x) {
            return Double.NaN;
        }
    }

    private Link() {
    }
}
