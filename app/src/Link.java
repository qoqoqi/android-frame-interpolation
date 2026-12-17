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

/** The app's settings and its connection to the broker. */
final class Link {
    static SharedPreferences prefs;
    private static Context app;
    private static volatile IBinder broker;
    private static volatile int shortLives;
    private static Handle handle;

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
                shortLives = SystemClock.elapsedRealtime() - since < 60000 ? shortLives + 1 : 0;
                if (shortLives >= 3) {
                    Starter.problem = "연결 프로그램이 계속 멈춰 자동 연결을 중단했습니다.";
                    Starter.note(Starter.problem);
                    return;
                }
                Starter.schedule(app);
                // the system holds jobs back while the device is hot, so do not only wait for that one
                if (Starter.enrolled() && auto()) new Thread(() -> Starter.start(app)).start();
            }, 0);
            broker = b;
            send();
            tidy(app);
        } catch (RemoteException ignored) {  // already gone
        }
    }

    /** The user asked for it: earlier ends of the broker no longer count. */
    static void again() {
        shortLives = 0;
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

    static boolean light() {
        return prefs.getBoolean("light", false);
    }

    static boolean fps() {
        return prefs.getBoolean("fps", true);
    }

    static void set(String key, boolean v) {
        prefs.edit().putBoolean(key, v).apply();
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
        b.putString("lead", stable() ? "3" : "auto");
        b.putBoolean("marks", marks());
        b.putBoolean("fps", fps());
        b.putBoolean("hold", hold());
        b.putBoolean("light", light());
        b.putBoolean("even", even());
        b.putBinder("handle", handle);
        b.putStringArrayList("games", new ArrayList<>(games()));
        call(Broker.SET, b);
    }

    /** Without a registration the app has no use for the permission that came with it. Only the broker can take it away. */
    static void tidy(Context c) {
        if (!Starter.busy && !Starter.enrolled() && Starter.allowed(c)) call(Broker.REVOKE, null);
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

    /** Null without a broker. */
    static Bundle status() {
        return call(Broker.STATUS, null);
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
            b.transact(code, d, r, 0);
            return code == Broker.STATUS ? r.readBundle(Link.class.getClassLoader()) : null;
        } catch (RemoteException e) {
            broker = null;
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
