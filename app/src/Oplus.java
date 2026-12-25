package local.fg.control;

import android.os.IBinder;
import android.os.Parcel;

/** The screen service of ColorOS. Runs in the broker. */
final class Oplus extends GameRate {
    private static final String NAME = "oplusscreenmode", FACE = "com.oplus.screenmode.IOplusScreenMode";
    private static final String KEPT = "debug.fg.oplus";  // gone after a restart of the device, as the request is

    /** Whether this may be a device with that service: for the app, which cannot always see it. */
    static boolean maker() {
        final String m = android.os.Build.MANUFACTURER;
        return m.equalsIgnoreCase("OPPO") || m.equalsIgnoreCase("OnePlus") || m.equalsIgnoreCase("realme");
    }

    static IBinder service() throws Throwable {
        return (IBinder) Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, NAME);
    }

    /** The number of the call here. It differs between versions, and another number would be another call: never guessed. */
    private static int code() throws Throwable {
        try {
            final java.lang.reflect.Field f = Class.forName(FACE + "$Stub").getDeclaredField("TRANSACTION_requestGameRefreshRate");
            f.setAccessible(true);
            return f.getInt(null);
        } catch (ReflectiveOperationException e) {
            if (android.os.Build.MODEL.equals("OPD2515")) return 12;  // known there
            throw new IllegalStateException("this system does not say how to ask for a rate");
        }
    }

    @Override boolean send(String app, int rate) throws Throwable {
        final IBinder s = service();
        if (s == null) throw new IllegalStateException("no " + NAME + " here");
        final int code = code();
        final Parcel d = Parcel.obtain(), r = Parcel.obtain();
        try {
            d.writeInterfaceToken(FACE);
            d.writeString(app);
            d.writeInt(rate);
            if (!s.transact(code, d, r, 0)) throw new IllegalStateException("call " + code + " is not known");
            r.readException();
            return r.readInt() != 0;
        } finally {
            d.recycle();
            r.recycle();
        }
    }

    @Override void keep(String app) {
        try {
            Class.forName("android.os.SystemProperties").getMethod("set", String.class, String.class).invoke(null, KEPT, app);
        } catch (Throwable ignored) {  // then it is only not taken back should this process be killed
        }
    }

    /** What a broker that was killed left behind. */
    void clean() throws Throwable {
        final String app = (String) Class.forName("android.os.SystemProperties").getMethod("get", String.class).invoke(null, KEPT);
        if (!app.isEmpty()) takeOver(app);
    }

    /** What that system says about lowering the rate without a touch, for the diagnostics. */
    static String idle(String dump) {
        final StringBuilder b = new StringBuilder();
        int n = 0;
        for (String l : dump.split("\n")) {
            if (!l.contains("TouchIdle") || ++n > 4) continue;
            b.append(b.length() == 0 ? "" : " | ").append(l.trim(), 0, Math.min(300, l.trim().length()));
        }
        return b.length() == 0 ? "nothing (" + dump.length() + " characters)" : b.toString();
    }
}
