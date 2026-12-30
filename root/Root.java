package local.fg.control;

import android.os.Build;
import android.os.IBinder;
import android.os.Parcel;

import java.util.Locale;

/**
 * AYN and Retroid ship a service that runs commands as root for their own apps, and any app may ask it. On those devices, and only
 * there, this asks it. The app starts the broker with it (Vendor), the engine loads the low-latency mode (Tap): the build puts this
 * file into both.
 */
final class Root {
    static final String SERVICE = "PServerBinder";
    private static volatile IBinder known;

    /** The two makers, by the name their systems give. Moorechip is the company behind Retroid. */
    static boolean maker(String name) {
        final String n = name == null ? "" : name.trim().toLowerCase(Locale.ROOT);
        return n.equals("ayn") || n.equals("moorechip") || n.equals("retroid") || n.equals("goretroid");
    }

    /** One of their devices, with the service in place. An app cannot put a service there, so the name is not somebody else's. */
    static boolean there() {
        if (!maker(Build.MANUFACTURER)) return false;
        IBinder b = known;
        if (b != null && b.isBinderAlive()) return true;
        // The service may not have started at LOCKED_BOOT_COMPLETED. Do not save a negative answer.
        // A later boot broadcast or manual connection can try again without restarting the app.
        known = b = service();
        return b != null && b.isBinderAlive();
    }

    private static IBinder service() {
        try {
            return (IBinder) Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, SERVICE);
        } catch (Exception | LinkageError e) {
            return null;
        }
    }

    /** The service drops a longer command without a word: somewhere above 290 characters on all three devices tried. */
    static final int LONGEST = 250;

    /** Runs a command of ours as root, without waiting for its end. False if the service did not take it. */
    static boolean run(String command) {
        if (!there() || command == null || command.length() > LONGEST) return false;
        final Parcel d = Parcel.obtain(), r = Parcel.obtain();
        try {
            final IBinder b = service();
            if (b == null) return false;
            d.writeStringArray(new String[]{command, "1"});
            return b.transact(0, d, r, 0);
        } catch (Exception e) {
            return false;
        } finally {
            d.recycle();
            r.recycle();
        }
    }

    private Root() {
    }
}
