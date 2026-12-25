package local.fg.control;

import static local.fg.control.Lang.t;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import android.os.SystemClock;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** The app's settings and its connection to the broker. */
final class Link {
    static SharedPreferences prefs;
    private static Context app;
    private static volatile IBinder broker;
    private static volatile int shortLives;
    private static long born;  // when this process started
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
    private static int asked;  // which question the answer belongs to; guarded by Link.class
    private static int replaced;  // the question whose missing answer replace() has dealt with; guarded by Link.class
    private static volatile IBinder hung;  // the broker whose silence was written down as a drop; its end is the same drop
    private static volatile boolean revokeSent;
    private static volatile long lastRevokeAt;

    static void init(Context c) {
        app = c.getApplicationContext();
        born = SystemClock.elapsedRealtime();
        handle = new Handle(app);
        prefs = c.getSharedPreferences("settings", Context.MODE_PRIVATE);
        if (!prefs.getBoolean("apart", false)) {  // the experiments have a switch each since 0.22
            put(Options.since021(Link::chosen));
            prefs.edit().putBoolean("apart", true).apply();
        }
        // A switch since 0.22.2, on as it always was, but off for who had already chosen what it takes away. Decided once, here:
        // from now on no other choice changes it.
        if (!prefs.contains("ease")) put(Map.of("ease", !chosen("fine") && !chosen("hud")));
    }

    static void connected(IBinder b) {
        try {
            final long since = SystemClock.elapsedRealtime();
            b.linkToDeath(() -> {
                if (broker != b) return;
                broker = null;
                handle.gone();
                final long lived = SystemClock.elapsedRealtime() - since;
                final boolean ours = Starter.ended(app, lived, b == hung);
                hung = null;
                final long wait;
                synchronized (Link.class) {
                    shortLives = lived < 60000 ? shortLives + 1 : 0;
                    wait = Policy.retryDelay(shortLives);
                }
                if (!Starter.enrolled() || !auto()) {
                    Starter.tellDropped(app);
                    return;
                }
                if (wait > 0) {  // it ends right after every start: try less often, but do not stay away for good
                    Starter.problem = ours ? t("이 기기는 무선 디버깅을 끄면 연결도 끊는 것 같습니다. 개발자 옵션에서 무선 디버깅을 직접 켠 뒤 '지금 연결'을 누르면 앱이 끄지 않습니다.", "This device seems to drop the connection when wireless debugging is turned off. Turn wireless debugging on yourself in the developer options and press 'Connect now'; the app then leaves it on.")
                            : t("연결 프로그램이 계속 멈춥니다. ", "The helper keeps stopping. Trying again in ") + wait / 60000 + t("분 뒤에 다시 연결해 봅니다.", " min.");
                    Starter.note(Starter.problem);
                    Starter.later(app, wait);
                    Starter.tellDropped(app);
                    return;
                }
                Starter.schedule(app);
                // the system holds jobs back while the device is hot, so do not only wait for that one
                new Thread(() -> {
                    if (!Starter.start(app)) Starter.tellDropped(app);
                }).start();
            }, 0);
            broker = b;
            synchronized (Link.class) {
                statusBusy = false;  // whatever still waits for an answer waits for the one before
                ++asked;
            }
            Starter.problem = "";  // whoever started it, also a PC
            Starter.tellConnected(app);
            engine();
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
        return broker != null && !stuck();
    }

    /**
     * The broker is there but has not answered for long. It counts as gone then, so that connecting again starts a new
     * one, which ends this one first; otherwise the app would show its last state for good.
     */
    private static boolean stuck() {
        synchronized (Link.class) {
            return statusBusy && SystemClock.elapsedRealtime() - lastStatusAt > 15000;
        }
    }

    /**
     * A broker that hangs does not die, so nothing tells us: whoever notices the missing answer starts a new one. Not at
     * once: after the device or this process slept, the time has passed while nobody could answer.
     */
    private static void replace() {
        final IBinder b = broker;
        SystemClock.sleep(3000);
        if (!stuck() || b == null || b != broker) return;
        hung = b;  // before the new one is started: that ends this one first
        Starter.unresponsive(app);
        Starter.note("연결 프로그램이 응답하지 않음");
        if (!Starter.enrolled() || !auto() || Starter.forgotten() || !Starter.start(app)) Starter.tellDropped(app);
    }

    /**
     * When only this process ended, the broker still runs and hands itself over again two seconds after noticing. A new
     * one started in that moment would end it, and the interpolation with it, for nothing. Waits that moment out.
     */
    static boolean comesBack() {
        while (!alive() && SystemClock.elapsedRealtime() - born < 5000) SystemClock.sleep(200);
        return alive();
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

    /** What the user chose, whether or not it applies now. */
    static boolean chosen(String key) {
        return prefs.getBoolean(key, Options.initial(key));
    }

    /** What of it applies. */
    static Options options() {
        return new Options(stable() ? "3" : lowLatency() ? "low" : "auto", Link::chosen);
    }

    /** Everything that is still being tried, off. */
    static void leaveLab() {
        final SharedPreferences.Editor e = prefs.edit();
        for (String key : Options.LAB) e.remove(key);
        e.apply();
        send();
    }

    /** Turns an experiment on or off, and what cannot be with it. Says what else changed. */
    static Map<String, Boolean> experiment(String key, boolean on) {
        final Map<String, Boolean> change = Options.with(key, on, Link::chosen);
        put(change);
        send();
        change.remove(key);
        return change;
    }

    private static void put(Map<String, Boolean> change) {
        final SharedPreferences.Editor e = prefs.edit();
        for (Map.Entry<String, Boolean> x : change.entrySet()) e.putBoolean(x.getKey(), x.getValue());
        e.apply();
    }

    /** Keep 120 Hz when the device is hot. */
    static boolean hold() {
        return prefs.getBoolean("hold", true);
    }

    /** Keep a faster screen at 120 Hz for games of 60 fps or less (Pin). */
    static boolean pin() {
        return prefs.getBoolean("pin", true);
    }

    static boolean fps() {
        return prefs.getBoolean("fps", true);
    }

    /** The frame rate window shows only the rate and whether it interpolates. */
    static boolean fpsSmall() {
        return prefs.getBoolean("fpsSmall", false);
    }

    static void set(String key, boolean v) {
        SharedPreferences.Editor editor = prefs.edit().putBoolean(key, v);
        if (v && key.equals("stable")) editor.putBoolean("lowLatency", false);
        if (v && key.equals("lowLatency")) editor.putBoolean("stable", false);
        editor.apply();
        send();
    }

    /** Steady, low latency, or neither: never both. */
    static void pace(boolean stable, boolean low) {
        prefs.edit().putBoolean("stable", stable).putBoolean("lowLatency", low && !stable).apply();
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
        b.putString("lead", options().lead);
        for (String key : Options.KEYS) b.putBoolean(key, chosen(key));
        b.putBoolean("fps", fps());
        b.putBoolean("fpsSmall", fpsSmall());
        b.putBoolean("hold", hold());
        b.putBoolean("pin", pin());
        b.putBinder("handle", handle);
        b.putStringArrayList("games", new ArrayList<>(games()));
        SEND.execute(() -> {
            Trial.load(app);
            b.putStringArrayList("tries", Trial.tries());
            call(Broker.SET, b);
        });
    }

    /** Hands the trial engine over, or tells the broker to go without one. In parts: a binder call takes less than a megabyte. */
    static void engine() {
        SEND.execute(() -> {
            Trial.load(app);
            final Pack p = Trial.pack;
            final byte[] all = p == null ? new byte[0] : p.file;
            int from = 0;
            do {
                final IBinder b = broker;
                if (b == null) return;  // the next one gets it when it connects
                final byte[] part = java.util.Arrays.copyOfRange(all, from, Math.min(all.length, from + 200000));
                final Parcel d = Parcel.obtain(), r = Parcel.obtain();
                try {
                    d.writeInt(all.length);
                    d.writeInt(from);
                    d.writeByteArray(part);
                    if (!b.transact(Broker.ENGINE, d, r, 0)) return;
                    r.readException();
                    final String wrong = r.readString();
                    if (wrong != null && !wrong.isEmpty()) {
                        Trial.problem = wrong;
                        return;
                    }
                } catch (RemoteException | RuntimeException e) {  // its end is dealt with elsewhere
                    return;
                } finally {
                    d.recycle();
                    r.recycle();
                }
                from += part.length;
            } while (from < all.length);
        });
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
        final int mine;
        synchronized (Link.class) {
            if (statusBusy && now - lastStatusAt > 15000) {  // see stuck()
                if (replaced != asked) {
                    replaced = asked;
                    new Thread(Link::replace, "fg-replace").start();
                }
                return null;
            }
            if (statusBusy || now - lastStatusAt < 700) return lastStatus;
            statusBusy = true;
            lastStatusAt = now;
            mine = ++asked;
        }
        new Thread(() -> {
            tidy(app);
            final Bundle s = status();
            final Pack p = Trial.pack;
            if (s != null && p != null && p.id.equals(s.getString("engineFailed", "")))
                Trial.drop(app, t("시험 엔진이 계속 멈춰 앱에 든 엔진으로 돌아왔습니다. ", "The trial engine kept stopping, so the one in the app is back. ") + Lang.told(s.getString("engineWhy", "")));
            synchronized (Link.class) {
                if (mine != asked) return;  // from a broker that has been replaced meanwhile
                lastStatus = s;
                statusBusy = false;
                if (s != null) hung = null;  // it answers again: a later end is a drop of its own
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
