package local.fg.control;

import android.Manifest;
import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.provider.Settings;
import android.util.Log;

import java.io.IOException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.NetworkInterface;
import java.net.Socket;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;

/** Starts the broker without a PC: turns wireless debugging on for a moment and connects to this device itself. Needs Wi-Fi. */
public class Starter extends JobService {
    private static final String WIRELESS = "adb_wifi_enabled", TAG = "fgcontrol";
    static volatile String problem = "";
    static volatile boolean busy;

    /** After a boot, and whenever the broker is gone. Waits for Wi-Fi by itself. */
    static void schedule(Context c) {
        if (!enrolled() || !Link.auto()) return;
        c.getSystemService(JobScheduler.class).schedule(new JobInfo.Builder(1, new ComponentName(c, Starter.class))
                .setRequiredNetwork(new NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI).removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).build())
                .setBackoffCriteria(30000, JobInfo.BACKOFF_POLICY_EXPONENTIAL).build());
    }

    static boolean enrolled() {
        return Link.prefs.getBoolean("enrolled", false);
    }

    public static class Boot extends BroadcastReceiver {
        @Override
        public void onReceive(Context c, Intent i) {
            if (Intent.ACTION_BOOT_COMPLETED.equals(i.getAction()) && !Link.alive()) schedule(c);
        }
    }

    @Override
    public boolean onStartJob(JobParameters p) {
        new Thread(() -> jobFinished(p, !start(this))).start();
        return true;
    }

    @Override
    public boolean onStopJob(JobParameters p) {
        return !Link.alive();
    }

    /** True once the broker runs. Blocks for up to about half a minute. */
    static boolean start(Context c) {
        synchronized (Starter.class) {
            if (Link.alive()) return true;
            busy = true;
            boolean mine = Link.prefs.getBoolean("wireless", false);  // left on when the app was ended in the middle
            try {
                if (!enrolled() || !allowed(c)) throw new IllegalStateException("처음 등록을 다시 해야 합니다.");
                // The broker ends together with the adb daemon, which without this would stop as soon as wireless debugging goes off.
                if (Settings.Global.getInt(c.getContentResolver(), Settings.Global.ADB_ENABLED, 0) != 1) throw new IllegalStateException("개발자 옵션에서 USB 디버깅을 켜 두세요. 꺼져 있으면 연결이 유지되지 않습니다.");
                if (!wifi(c)) throw new IllegalStateException("와이파이에 연결되어 있지 않습니다.");
                if (Settings.Global.getInt(c.getContentResolver(), WIRELESS, 0) != 1) {
                    mine = true;
                    Link.prefs.edit().putBoolean("wireless", true).commit();
                    Settings.Global.putInt(c.getContentResolver(), WIRELESS, 1);
                }
                final int port = port(c);
                if (port <= 0) throw new IllegalStateException("무선 디버깅이 켜지지 않았습니다. 화면에 허용 여부를 묻는 창이 있으면 '항상 허용'을 선택하세요.");
                try (Adb a = new Adb(c, port, false)) {
                    Log.i(TAG, a.shell(command(c)));
                }
                for (int i = 0; i < 50 && !Link.alive(); ++i) Thread.sleep(100);
                if (!Link.alive()) throw new IllegalStateException("연결 프로그램이 시작되지 않았습니다.");
                problem = "";
                return true;
            } catch (Exception e) {
                Log.w(TAG, "start", e);
                problem = e instanceof IllegalStateException ? e.getMessage() : e instanceof Adb.Refused ? "이 기기가 앱의 등록을 기억하지 못합니다. 처음 등록을 다시 해 주세요." : "연결하지 못했습니다: " + e.getMessage();
                return false;
            } finally {
                if (mine && allowed(c)) {
                    Settings.Global.putInt(c.getContentResolver(), WIRELESS, 0);
                    Link.prefs.edit().remove("wireless").apply();
                }
                busy = false;
            }
        }
    }

    /** Once, with the help of a PC (start.py --auto): the daemon listens on `port` and asks the user about our key. */
    static void enroll(Context c, int port) {
        synchronized (Starter.class) {
            busy = true;
            try (Adb a = new Adb(c, port, true)) {
                a.shell("pm grant " + Broker.PKG + " " + Manifest.permission.WRITE_SECURE_SETTINGS);
                if (!allowed(c)) throw new IllegalStateException("기기가 권한을 주지 않았습니다.");
                Link.prefs.edit().putBoolean("enrolled", true).commit();
                a.shell("touch /data/local/tmp/fg_enrolled");
                problem = "";
            } catch (Exception e) {
                Log.w(TAG, "enroll", e);
                problem = "등록하지 못했습니다: " + e.getMessage();
            } finally {
                busy = false;
            }
        }
    }

    static boolean allowed(Context c) {
        return c.checkSelfPermission(Manifest.permission.WRITE_SECURE_SETTINGS) == PackageManager.PERMISSION_GRANTED;
    }

    /** Takes the registration back. What runs now goes on until the device is switched off. */
    static void withdraw(Context c) {
        synchronized (Starter.class) {
            c.getSystemService(JobScheduler.class).cancel(1);
            try {
                Adb.forget(c);
                if (Link.prefs.getBoolean("wireless", false) && allowed(c)) Settings.Global.putInt(c.getContentResolver(), WIRELESS, 0);
                Link.prefs.edit().remove("wireless").remove("enrolled").commit();
                problem = "";
                Link.tidy(c);
            } catch (Exception e) {
                Log.w(TAG, "withdraw", e);
                problem = "등록을 해제하지 못했습니다: " + e.getMessage();
            }
        }
    }

    private static String command(Context c) {
        final String apk = c.getApplicationInfo().sourceDir;
        return "CLASSPATH=" + apk + " setsid app_process / --nice-name=fg_broker " + Broker.PKG + ".Broker " + apk + " </dev/null >" + Broker.DIR + ".log 2>&1 & sleep 1";
    }

    private static boolean wifi(Context c) {
        ConnectivityManager m = c.getSystemService(ConnectivityManager.class);
        for (Network n : m.getAllNetworks()) {
            NetworkCapabilities k = m.getNetworkCapabilities(n);
            if (k != null && k.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) return true;
        }
        return false;
    }

    // Wireless debugging picks a new port every time and announces it on the network. Other devices may do so too.
    private static int port(Context c) throws Exception {
        final NsdManager m = c.getSystemService(NsdManager.class);
        final LinkedBlockingQueue<NsdServiceInfo> found = new LinkedBlockingQueue<>(), resolved = new LinkedBlockingQueue<>();
        NsdManager.DiscoveryListener l = new NsdManager.DiscoveryListener() {
            @Override public void onServiceFound(NsdServiceInfo i) { found.add(i); }
            @Override public void onServiceLost(NsdServiceInfo i) { }
            @Override public void onDiscoveryStarted(String t) { }
            @Override public void onDiscoveryStopped(String t) { }
            @Override public void onStartDiscoveryFailed(String t, int e) { }
            @Override public void onStopDiscoveryFailed(String t, int e) { }
        };
        m.discoverServices("_adb-tls-connect._tcp", NsdManager.PROTOCOL_DNS_SD, l);
        try {
            for (final long end = System.nanoTime() + 20_000_000_000L; System.nanoTime() < end; ) {
                final NsdServiceInfo i = found.poll(1, TimeUnit.SECONDS);
                if (i == null) continue;
                m.resolveService(i, new NsdManager.ResolveListener() {
                    @Override public void onResolveFailed(NsdServiceInfo x, int e) { }
                    @Override public void onServiceResolved(NsdServiceInfo x) { resolved.add(x); }
                });
                final NsdServiceInfo r = resolved.poll(3, TimeUnit.SECONDS);
                if (r == null) {
                    found.add(i);  // try again
                    continue;
                }
                final InetAddress h = r.getHost();
                if (h == null || NetworkInterface.getByInetAddress(h) == null) continue;
                try (Socket s = new Socket()) {  // announcements of earlier ports live on for a while
                    s.connect(new InetSocketAddress("127.0.0.1", r.getPort()), 1000);
                    return r.getPort();
                } catch (IOException e) {
                    Thread.sleep(300);
                    found.add(i);
                }
            }
            return 0;
        } finally {
            m.stopServiceDiscovery(l);
        }
    }
}
