package local.fg.control;

import android.Manifest;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.os.Build;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/** Asks GitHub once a day which release is the latest, tells the user about a newer one and, when the user presses the button, hands it to the system to install. */
public class Update extends JobService {
    private static final String RELEASES = "https://github.com/qoqoqi/android-frame-interpolation/releases/";
    static final String PAGE = RELEASES + "latest";
    private static final int ID = 2;
    private static final long DAY = 24 * 3600 * 1000L;
    static volatile boolean busy;
    private static final String SESSION = "updateSession";
    private static final long APPROVAL_WINDOW = 10 * 60 * 1000L;
    private static volatile long waitingUntil;

    static boolean waiting() {
        return android.os.SystemClock.elapsedRealtime() < waitingUntil;
    }

    static boolean protectSession(boolean active, boolean sealed, long age) {
        return active || (sealed && age >= 0 && age < APPROVAL_WINDOW);
    }
    static volatile String problem = "";

    static boolean on() {
        return Link.prefs.getBoolean("update", true);
    }

    static void schedule(Context c) {
        final JobScheduler s = c.getSystemService(JobScheduler.class);
        if (!on()) s.cancel(ID);
        else if (s.getPendingJob(ID) == null)
            s.schedule(new JobInfo.Builder(ID, new ComponentName(c, Update.class)).setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY).setPeriodic(DAY).setPersisted(true).build());
        if (newest(c) == null) c.getSystemService(NotificationManager.class).cancel(ID);
    }

    private Check running;  // accessed on the main thread

    private static final class Check {
        volatile boolean cancelled;
        volatile HttpURLConnection connection;

        void cancel() {
            cancelled = true;
            final HttpURLConnection h = connection;
            if (h != null) new Thread(h::disconnect).start();  // never block the job callback
        }

        String fetch() {
            if (cancelled || !on()) return null;
            try {
                final HttpURLConnection h = open(PAGE);
                connection = h;
                try {
                    if (cancelled) return null;
                    h.setRequestMethod("HEAD");
                    h.setInstanceFollowRedirects(false);
                    return version(h.getHeaderField("Location"));
                } finally {
                    connection = null;
                    h.disconnect();
                }
            } catch (IOException | RuntimeException e) {  // offline or disconnected by onStopJob
                return null;
            }
        }
    }

    @Override
    public boolean onStartJob(JobParameters p) {
        final Check check = new Check();
        running = check;
        new Thread(() -> {
            final String v = check.fetch();
            getMainExecutor().execute(() -> {
                if (running != check) return;
                running = null;
                try {
                    publish(this, v);
                } finally {
                    jobFinished(p, false);
                }
            });
        }).start();
        return true;
    }

    @Override
    public boolean onStopJob(JobParameters p) {
        if (running != null) running.cancel();
        running = null;
        return false;
    }

    /** For the app's window: the daily job can be late. */
    static void look(Context c) {
        if (!on() || Math.abs(System.currentTimeMillis() - Link.prefs.getLong("checked", 0)) <= DAY) return;
        final Context app = c.getApplicationContext();
        new Thread(() -> {
            final String v = new Check().fetch();
            app.getMainExecutor().execute(() -> publish(app, v));
        }).start();
    }

    private static void publish(Context c, String v) {
        if (v == null || !on()) return;
        Link.prefs.edit().putString("latest", v).putLong("checked", System.currentTimeMillis()).apply();
        tell(c);
    }

    private static HttpURLConnection open(String at) throws IOException {
        final HttpURLConnection h = (HttpURLConnection) new URL(at).openConnection();
        h.setRequestProperty("User-Agent", "frame-interpolation");  // the usual one names the device
        h.setConnectTimeout(10000);
        h.setReadTimeout(10000);
        return h;
    }

    /** Fetches the new version and hands it over. The system asks the user, and takes it only with the signature of the installed app. */
    static void install(Context c) {
        final String v = newest(c);
        synchronized (Update.class) {
            if (busy || waiting() || v == null) return;
            busy = true;
        }
        problem = "";
        final PackageInstaller all = c.getPackageManager().getPackageInstaller();
        int id = -1;
        try {
            // The process may have restarted while the system confirmation screen was open.
            for (PackageInstaller.SessionInfo x : all.getMySessions()) {
                if (!Broker.PKG.equals(x.getAppPackageName())) continue;
                long age = System.currentTimeMillis() - x.getCreatedMillis();
                if (protectSession(x.isActive(), x.isSealed(), age)) {
                    problem = "이전 설치 요청이 진행 중입니다. 설치 창을 확인하고 잠시 후 다시 시도하세요.";
                    busy = false;
                    return;
                }
                all.abandonSession(x.getSessionId());
            }
            final HttpURLConnection h = open(RELEASES + "download/v" + v + "/frame-interpolation-" + v + ".apk");
            try {
                if (h.getResponseCode() != 200) throw new IOException("응답 " + h.getResponseCode());
                final long size = h.getContentLengthLong();
                final PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
                p.setAppPackageName(Broker.PKG);
                id = all.createSession(p);
                try (PackageInstaller.Session s = all.openSession(id)) {
                    long n = 0;
                    try (InputStream in = h.getInputStream(); OutputStream out = s.openWrite("app", 0, size)) {
                        final byte[] b = new byte[65536];
                        for (int k; (k = in.read(b)) > 0; n += k) out.write(b, 0, k);
                        s.fsync(out);
                    }
                    if (size >= 0 && n != size) throw new IOException(n + " / " + size);
                    Link.prefs.edit().putInt(SESSION, id).apply();
                    s.commit(PendingIntent.getBroadcast(c, id, new Intent(c, Result.class).putExtra(SESSION, id), PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE).getIntentSender());
                }
            } finally {
                h.disconnect();
            }
        } catch (IOException | RuntimeException e) {
            if (id >= 0) Link.prefs.edit().remove(SESSION).apply();
            if (id >= 0) try {
                all.abandonSession(id);
            } catch (RuntimeException ignored) {  // already gone
            }
            problem = "받지 못했습니다. 와이파이를 확인하고 다시 누르거나 PC의 새 설치도구로 업데이트하세요. (" + e.getMessage() + ")";
            busy = false;
        }
    }

    /** What the system says about the new version. After a success this process is replaced. */
    public static class Result extends BroadcastReceiver {
        @Override
        public void onReceive(Context c, Intent i) {
            final int id = i.getIntExtra(SESSION, -1);
            if (id < 0 || id != Link.prefs.getInt(SESSION, -1)) return;
            final int s = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
            // the settings page where the user allowed this app to install can still be there: without CLEAR_TASK it would come to the front instead of the question
            if (s == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                waitingUntil = android.os.SystemClock.elapsedRealtime() + APPROVAL_WINDOW;
                busy = false;
                c.startActivity(((Intent) i.getParcelableExtra(Intent.EXTRA_INTENT)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK));
                return;
            }
            Link.prefs.edit().remove(SESSION).apply();
            waitingUntil = 0;
            busy = false;
            if (s != PackageInstaller.STATUS_SUCCESS && s != PackageInstaller.STATUS_FAILURE_ABORTED)
                problem = "설치하지 못했습니다. PC의 새 설치도구로 업데이트하세요. (" + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE) + ")";
        }
    }

    /** ".../tag/v0.11" gives "0.11"; null for anything else. */
    static String version(String location) {
        final String v = location == null ? "" : location.substring(location.lastIndexOf('/') + 1);
        return v.matches("v\\d{1,4}(\\.\\d{1,4}){1,3}") ? v.substring(1) : null;
    }

    /** 0.10 comes after 0.9. */
    static boolean newer(String a, String b) {
        final String[] x = a.split("\\."), y = b.split("\\.");
        for (int i = 0; i < Math.max(x.length, y.length); ++i) {
            final int d = (i < x.length ? Integer.parseInt(x[i]) : 0) - (i < y.length ? Integer.parseInt(y[i]) : 0);
            if (d != 0) return d > 0;
        }
        return false;
    }

    static String installed(Context c) {
        try {
            return c.getPackageManager().getPackageInfo(Broker.PKG, 0).versionName;
        } catch (PackageManager.NameNotFoundException e) {  // it is this app
            throw new IllegalStateException(e);
        }
    }

    /** The version to tell the user about, or null. */
    static String newest(Context c) {
        final String v = Link.prefs.getString("latest", "");
        return on() && !v.isEmpty() && newer(v, installed(c)) ? v : null;
    }

    static boolean mayNotify(Context c) {
        return c.getSystemService(NotificationManager.class).areNotificationsEnabled()
                && (Build.VERSION.SDK_INT < 33 || c.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED);
    }

    /** Once per version, without a sound: it may come in the middle of a game. */
    static void tell(Context c) {
        final String v = newest(c);
        if (v == null || !mayNotify(c) || v.equals(Link.prefs.getString("told", ""))) return;
        final NotificationManager m = c.getSystemService(NotificationManager.class);
        m.createNotificationChannel(new NotificationChannel("update", "새 버전 알림", NotificationManager.IMPORTANCE_LOW));
        m.notify(ID, new Notification.Builder(c, "update").setSmallIcon(c.getResources().getIdentifier("tile", "drawable", Broker.PKG))
                .setContentTitle("프레임 보간 새 버전: " + v).setContentText("눌러서 업데이트하세요.").setAutoCancel(true)
                .setContentIntent(PendingIntent.getActivity(c, 0, new Intent(c, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_IMMUTABLE)).build());
        Link.prefs.edit().putString("told", v).apply();
    }
}
