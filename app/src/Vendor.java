package local.fg.control;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** AYN and Retroid: the maker's root service starts the broker. No PC, registration, Wi-Fi or USB debugging. The broker gives root up at once (Broker.lower). */
final class Vendor {
    private static final String HOME = "/data/local/tmp/fg";  // where the engine puts what is to be loaded after a boot
    /** The service did not start the broker: this process goes the ordinary way from now on. */
    static volatile boolean failed;

    static boolean usable() {
        return Root.there() && !failed;
    }

    /** The user has connected this way before, so the app may do it again by itself. */
    static boolean known() {
        return usable() && Link.prefs.getBoolean("vendor", false);
    }

    /** Starts the broker, which finds the path of the app in CLASSPATH and makes its own log (Broker.lower). Null for a path the shell would read as more than one. */
    static String start(String apk) {
        if (!apk.matches("[A-Za-z0-9/._=~+-]+")) return null;
        return "CLASSPATH=" + apk + " setsid app_process / --nice-name=" + Which.BROKER + " " + Which.CODE + ".Broker lower </dev/null >/dev/null 2>&1 &";
    }

    /** After a boot, also before the first unlock, when the settings of the app cannot be read yet: boot.sh knows what the user wants. */
    public static class Boot extends BroadcastReceiver {
        @Override
        public void onReceive(Context c, Intent i) {
            final String a = i.getAction();  // the later one in case the first was missed; boot.sh acts once per boot
            if (!Intent.ACTION_LOCKED_BOOT_COMPLETED.equals(a) && !Intent.ACTION_BOOT_COMPLETED.equals(a) || !Root.there()) return;
            Root.run("[ -f " + HOME + "/keep ] && setsid sh " + HOME + "/boot.sh </dev/null >/dev/null 2>&1 &");
        }
    }

    private Vendor() {
    }
}
