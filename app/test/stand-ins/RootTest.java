package local.fg.control;

import android.os.Build;
import android.os.IBinder;
import android.os.Parcel;
import android.os.ServiceManager;

/** Host-only stand-ins: no transaction may be made by a service-discovery test. */
public class RootTest {
    private static class Fake implements IBinder {
        boolean alive = true;
        public boolean isBinderAlive() { return alive; }
        public boolean transact(int n, Parcel d, Parcel r, int flags) { throw new AssertionError("unexpected transaction"); }
    }

    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    public static void main(String[] args) {
        if (args.length != 0) {
            check(!Root.there() && ServiceManager.calls == 0);  // never ask on an unrelated device
            System.out.println("vendor root service: manufacturer gate ok");
            return;
        }
        Build.MANUFACTURER = "AYN";
        check(!Root.there() && ServiceManager.calls == 1);  // locked boot: not yet started
        final Fake first = new Fake();
        ServiceManager.found = first;
        check(Root.there() && ServiceManager.calls == 2);  // later boot, same process
        check(Root.there() && ServiceManager.calls == 2);  // live Binder need not be looked up repeatedly
        first.alive = false;
        ServiceManager.found = null;
        check(!Root.there() && ServiceManager.calls == 3);
        ServiceManager.found = new Fake();
        check(Root.there() && ServiceManager.calls == 4);  // service restarted
        System.out.println("vendor root service: late availability and restart ok");
    }
}
