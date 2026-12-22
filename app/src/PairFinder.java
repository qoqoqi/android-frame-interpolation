package local.fg.control;

import android.content.Context;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.os.Handler;
import android.os.Looper;

import java.net.InetAddress;
import java.net.NetworkInterface;
import java.util.ArrayDeque;
import java.util.Collections;
import java.util.function.IntConsumer;

/**
 * Listens for the pairing service this device announces while its "pair with pairing code" dialog is open. Only an
 * announcement whose address is one of this device's own counts: another device on the Wi-Fi may announce one too. Even
 * a false one would learn nothing, since the code itself never crosses the connection.
 *
 * The system looks up one announcement at a time and turns the others down, so they wait in a line here, and one that
 * failed is asked again for as long as it is announced.
 */
final class PairFinder {
    private final Handler main = new Handler(Looper.getMainLooper());
    private final NsdManager nsd;
    private final IntConsumer tell;  // on the main thread: the port, 0 when the dialog closed
    private final ArrayDeque<NsdServiceInfo> line = new ArrayDeque<>();
    private NsdManager.DiscoveryListener listening;
    private boolean asking;
    private String mine = "";
    private int port;

    PairFinder(Context c, IntConsumer tell) {
        nsd = c.getSystemService(NsdManager.class);
        this.tell = tell;
    }

    /** Main thread, like stop(). */
    void start() {
        if (listening != null) return;
        final NsdManager.DiscoveryListener l = new NsdManager.DiscoveryListener() {
            @Override public void onServiceFound(NsdServiceInfo i) {
                main.post(() -> {
                    if (listening != this) return;
                    line.add(i);
                    next();
                });
            }
            @Override public void onServiceLost(NsdServiceInfo i) {
                main.post(() -> {
                    if (listening != this) return;
                    line.removeIf(x -> x.getServiceName().equals(i.getServiceName()));
                    if (i.getServiceName().equals(mine)) set("", 0);
                });
            }
            @Override public void onDiscoveryStarted(String t) { }
            @Override public void onDiscoveryStopped(String t) { }
            @Override public void onStartDiscoveryFailed(String t, int e) {
                Starter.note("페어링 창 알림 듣기 실패 " + e);
            }
            @Override public void onStopDiscoveryFailed(String t, int e) { }
        };
        listening = l;
        try {
            nsd.discoverServices("_adb-tls-pairing._tcp", NsdManager.PROTOCOL_DNS_SD, l);
        } catch (RuntimeException e) {
            listening = null;
        }
    }

    void stop() {
        final NsdManager.DiscoveryListener l = listening;
        listening = null;
        line.clear();
        set("", 0);
        if (l == null) return;
        try {
            nsd.stopServiceDiscovery(l);
        } catch (RuntimeException ignored) {  // it never started
        }
    }

    private void next() {
        if (asking || line.isEmpty() || listening == null) return;
        final NsdServiceInfo i = line.poll();
        asking = true;
        try {
            nsd.resolveService(i, new NsdManager.ResolveListener() {
                @Override public void onResolveFailed(NsdServiceInfo x, int e) {
                    main.post(() -> {
                        line.add(i);  // onServiceLost takes it out when it is gone
                        main.postDelayed(() -> {
                            asking = false;
                            next();
                        }, 500);
                    });
                }
                @Override public void onServiceResolved(NsdServiceInfo x) {
                    final boolean ours = own(x.getHost());
                    main.post(() -> {
                        asking = false;
                        if (ours && listening != null) set(i.getServiceName(), x.getPort());
                        next();
                    });
                }
            });
        } catch (RuntimeException e) {
            asking = false;
        }
    }

    private void set(String name, int p) {
        mine = name;
        if (p == port) return;
        port = p;
        tell.accept(p);
    }

    static boolean own(InetAddress a) {
        if (a == null) return false;
        try {
            for (NetworkInterface n : Collections.list(NetworkInterface.getNetworkInterfaces()))
                for (InetAddress x : Collections.list(n.getInetAddresses())) if (x.equals(a)) return true;
        } catch (Exception ignored) {
        }
        return false;
    }
}
