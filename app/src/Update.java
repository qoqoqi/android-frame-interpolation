package local.fg.control;

import static local.fg.control.Lang.t;

import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/** Only when the user presses the button: asks GitHub which release is the latest and, on the other button, hands it to the system to install. */
public class Update extends JobService {
    static final String RELEASES = "https://github.com/qoqoqi/android-frame-interpolation/releases/";
    static final String PAGE = Which.BETA ? RELEASES : RELEASES + "latest";
    /** Betas are pre-releases, which "latest" never points to: their tags have to be read from the list. */
    private static final String LIST = "https://api.github.com/repos/qoqoqi/android-frame-interpolation/releases?per_page=50";
    private static final int ID = 2;
    private static final long MAX_APK = 200L * 1024 * 1024;  // far above any real release; a lying or endless body must not fill the storage
    static volatile boolean busy;
    private static final String SESSION = "updateSession";
    private static final long APPROVAL_WINDOW = 10 * 60 * 1000L;
    private static volatile long waitingUntil;

    /** The system asked and nobody has answered yet. Its window can be out of reach by now (it is not in recents), so this only changes what the button says. */
    static boolean waiting() {
        return android.os.SystemClock.elapsedRealtime() < waitingUntil;
    }
    static volatile String problem = "";

    /** Versions before 0.15 looked for a new version once a day by themselves; that job and its notification are removed. */
    static void cancelOld(Context c) {
        c.getSystemService(JobScheduler.class).cancel(ID);
        c.getSystemService(NotificationManager.class).cancel(ID);
    }

    private static final class Check {
        volatile boolean cancelled;
        volatile HttpURLConnection connection;

        void cancel() {
            cancelled = true;
            final HttpURLConnection h = connection;
            if (h != null) new Thread(h::disconnect).start();  // never block the job callback
        }

        String fetch() {
            if (cancelled) return null;
            try {
                final HttpURLConnection h = open(Which.BETA ? LIST : PAGE);
                connection = h;
                try {
                    if (cancelled) return null;
                    if (Which.BETA) {
                        if (h.getResponseCode() != 200) return null;
                        try (InputStream in = h.getInputStream()) {
                            return beta(new String(Pack.read(in, 8 << 20), java.nio.charset.StandardCharsets.UTF_8));
                        }
                    }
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

    /** The job of earlier versions: it is cancelled and never scheduled again. */
    @Override
    public boolean onStartJob(JobParameters p) {
        return false;
    }

    @Override
    public boolean onStopJob(JobParameters p) {
        return false;
    }

    /** What the last tap on "업데이트 확인" found: "" before the first, "same", "newer" or "offline". */
    static volatile String checked = "";
    static volatile boolean checking;

    /** Only on the user's tap: asks GitHub for the number of the latest release. `done` runs on the main thread. */
    static void check(Context c, Runnable done) {
        synchronized (Update.class) {
            if (checking) return;
            checking = true;
        }
        final Context app = c.getApplicationContext();
        new Thread(() -> {
            final String v = new Check().fetch();
            app.getMainExecutor().execute(() -> {
                checking = false;
                if (v == null) checked = "offline";
                else {
                    Link.prefs.edit().putString("latest", v).apply();
                    checked = newest(app) != null ? "newer" : "same";
                }
                done.run();
            });
        }).start();
    }

    static HttpURLConnection open(String at) throws IOException {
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
            if (busy || v == null) return;
            busy = true;
            waitingUntil = 0;
        }
        problem = "";
        final PackageInstaller all = c.getPackageManager().getPackageInstaller();
        int id = -1;
        try {
            for (PackageInstaller.SessionInfo x : all.getMySessions()) {
                if (!Broker.PKG.equals(x.getAppPackageName())) continue;
                if (x.isActive()) {  // being installed right now; one that only waits for the answer is not active
                    problem = t("설치하고 있습니다. 잠시 뒤에도 그대로면 다시 누르세요.", "Installing. If nothing changes in a while, press again.");
                    busy = false;
                    return;
                }
                Link.prefs.edit().remove(SESSION).apply();  // so that Result does not take the end of this one for news of the next
                all.abandonSession(x.getSessionId());
            }
            final HttpURLConnection h = open(RELEASES + (Which.BETA ? "download/app-" + v + "-beta/frame-interpolation-" + v + "-beta.apk" : "download/v" + v + "/frame-interpolation-" + v + ".apk"));
            try {
                if (h.getResponseCode() != 200) throw new IOException(t("응답 ", "response ") + h.getResponseCode());
                final long size = h.getContentLengthLong();
                if (size > MAX_APK) throw new IOException(t("파일이 너무 큽니다: ", "the file is too large: ") + size);
                final PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
                p.setAppPackageName(Broker.PKG);
                id = all.createSession(p);
                try (PackageInstaller.Session s = all.openSession(id)) {
                    long n = 0;
                    try (InputStream in = h.getInputStream(); OutputStream out = s.openWrite("app", 0, size)) {
                        final byte[] b = new byte[65536];
                        for (int k; (k = in.read(b)) > 0; n += k) {
                            if (n + k > MAX_APK) throw new IOException(t("파일이 너무 큽니다", "the file is too large"));
                            out.write(b, 0, k);
                        }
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
            problem = t("받지 못했습니다. 와이파이를 확인하고 다시 누르거나 PC의 새 설치도구로 업데이트하세요. (", "Could not download. Check Wi-Fi and press again, or update with the new installer on a PC. (") + e.getMessage() + ")";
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
                problem = t("설치하지 못했습니다. PC의 새 설치도구로 업데이트하세요. (", "Could not install. Update with the new installer on a PC. (") + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE) + ")";
        }
    }

    /** ".../tag/v0.11" gives "0.11"; null for anything else. */
    static String version(String location) {
        final String v = location == null ? "" : location.substring(location.lastIndexOf('/') + 1);
        return v.matches("v\\d{1,4}(\\.\\d{1,4}){1,3}") ? v.substring(1) : null;
    }

    /** The newest beta in GitHub's list of releases; "0" where there is none, so that nothing is newer than this one. */
    static String beta(String list) {
        String best = "0";
        final java.util.regex.Matcher m = java.util.regex.Pattern.compile("\"tag_name\"\\s*:\\s*\"app-(\\d{1,4}(?:\\.\\d{1,4}){1,3})-beta\"").matcher(list);
        while (m.find()) if (newer(m.group(1), best)) best = m.group(1);
        return best;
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
        return !v.isEmpty() && newer(v, installed(c)) ? v : null;
    }
}
