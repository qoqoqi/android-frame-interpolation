package local.fg.control;

import static local.fg.control.Lang.t;

import android.Manifest;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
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
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.hardware.display.DisplayManager;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.os.Build;
import android.os.Bundle;
import android.os.PowerManager;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;
import android.view.Display;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.FileAlreadyExistsException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;
import java.util.TreeSet;
import java.util.UUID;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;

/** Starts the broker without a PC: turns wireless debugging on for a moment and connects to this device itself. Needs Wi-Fi. */
public class Starter extends JobService {
    private static final String WIRELESS = "adb_wifi_enabled", TAG = "fgcontrol";
    static volatile String problem = "", step = "";  // step: what the user can do while it is busy
    private static final Object LOCK = new Object(), WIRELESS_LOCK = new Object();  // the latter only around the short setting writes
    private static long began, off;  // off: when we last switched wireless debugging off
    static volatile boolean busy, enrolling;
    private static final java.util.concurrent.atomic.AtomicBoolean revoking = new java.util.concurrent.atomic.AtomicBoolean();
    private static String lost() {
        return t("연결이 끊겼습니다. 자동 연결을 등록해 두면 와이파이에 연결되어 있을 때 앱이 스스로 다시 연결합니다.", "The connection was lost. If you register for automatic connection, the app connects again by itself while on Wi-Fi.");
    }
    private static volatile boolean died;  // the log of the last broker may say why

    /** After a boot, and whenever the broker is gone. Waits for Wi-Fi by itself. */
    static void schedule(Context c) {
        later(c, 0);
    }

    static void autoChanged(Context c, boolean enabled) {
        if (!enabled) c.getSystemService(JobScheduler.class).cancel(1);
        else if (!Link.alive()) schedule(c);
    }

    /** The same, but not before `wait` ms have passed. */
    static void later(Context c, long wait) {
        tidyWireless(c);
        if (!returns()) return;
        if (Vendor.known()) {  // needs no Wi-Fi
            c.getSystemService(JobScheduler.class).schedule(new JobInfo.Builder(1, new ComponentName(c, Starter.class)).setMinimumLatency(Math.max(wait, 1)).setOverrideDeadline(Math.max(wait, 1) + 5000)
                    .setBackoffCriteria(30000, JobInfo.BACKOFF_POLICY_EXPONENTIAL).build());
            return;
        }
        final JobInfo.Builder b = new JobInfo.Builder(1, new ComponentName(c, Starter.class))
                .setRequiredNetwork(new NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI).removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).build())
                .setBackoffCriteria(30000, JobInfo.BACKOFF_POLICY_EXPONENTIAL);
        // Expedited: an app that was not opened for some days is in a standby bucket whose ordinary jobs may wait for hours.
        if (wait > 0) b.setMinimumLatency(wait);
        else b.setExpedited(true);
        c.getSystemService(JobScheduler.class).schedule(b.build());
    }

    /** The device refused our key more than once: only a new registration helps, so nothing tries by itself any more. */
    static boolean forgotten() {
        return Link.prefs.getInt("refused", 0) >= Policy.REFUSALS;
    }

    /** When the device drops our key, 0 for never, -1 when it cannot be known (registered before we wrote it down). */
    static long expires(Context c) {
        final long at = Link.prefs.getLong("enrolledAt", 0), allowed = allowedTime(c);
        return allowed == 0 ? 0 : at == 0 ? -1 : Policy.expires(at, allowed);
    }

    private static long allowedTime(Context c) {
        try {
            return Settings.Global.getLong(c.getContentResolver(), "adb_allowed_connection_time", Policy.KEY_DAYS * Policy.DAY);
        } catch (RuntimeException e) {  // a system that does not let apps read it
            return Policy.KEY_DAYS * Policy.DAY;
        }
    }

    /** Whether the app connects again by itself. */
    static boolean returns() {
        return Link.auto() && (Vendor.known() || enrolled() && !forgotten());
    }

    static boolean enrolled() {
        return Link.prefs.getBoolean("enrolled", false);
    }

    /**
     * Wireless debugging we switched on and never switched off because the app ended in the middle. An attempt takes
     * a minute or so; anything older than that is not an attempt any more, so it goes off again. What the user
     * switched on themselves has no mark of ours and is left alone.
     */
    static void tidyWireless(Context c) {
        synchronized (WIRELESS_LOCK) {
            if (busy || enrolling || !Link.prefs.getBoolean("wireless", false)) return;
            final long at = Link.prefs.getLong("wirelessAt", 0);
            if (at != 0 && System.currentTimeMillis() - at < 300000) return;  // a recent attempt may still be cleaning up
            if (allowed(c) && setting(c, WIRELESS) == 1) Settings.Global.putInt(c.getContentResolver(), WIRELESS, 0);
            Link.prefs.edit().remove("wireless").remove("wirelessAt").commit();
            note("남아 있던 무선 디버깅을 끔");
        }
    }

    public static class Boot extends BroadcastReceiver {
        @Override
        public void onReceive(Context c, Intent i) {
            if (Intent.ACTION_BOOT_COMPLETED.equals(i.getAction()) && !Link.alive()) schedule(c);
            // A new version ended the old broker, which starts its successor by itself. Look after it once it had the time.
            if (Intent.ACTION_MY_PACKAGE_REPLACED.equals(i.getAction())) later(c, 20000);
        }
    }

    @Override
    public boolean onStartJob(JobParameters p) {
        if (!returns()) return false; // the preference may have changed while the job waited for Wi-Fi
        new Thread(() -> {
            final boolean ok = start(this);
            if (!ok) tellDropped(this);
            jobFinished(p, !ok && returns());
        }).start();
        return true;
    }

    @Override
    public boolean onStopJob(JobParameters p) {
        return !Link.alive();
    }

    /** True once the broker runs. Blocks for up to about a minute. */
    static boolean start(Context c) {
        synchronized (Starter.class) {
            if (Link.alive()) return true;
            if (enrolling) return false;
            tidyWireless(c);  // left on by an attempt that died long ago: that one is not ours to keep
            busy = true;
            if (Link.comesBack()) {
                busy = false;
                return true;
            }
            begin("연결 시작");
            if (Vendor.usable()) {
                try {
                    if (vendor(c)) return true;
                    if (!enrolled()) return false;
                    begin("adb로 연결 시작");
                    busy = true;
                } finally {
                    if (Link.alive() || !enrolled()) busy = false;
                }
            }
            boolean mine = Link.prefs.getBoolean("wireless", false);  // left on when the app was ended in the middle
            String phase = "등록 및 설정 변경 권한 확인";
            try {
                if (!enrolled() || !allowed(c)) throw new IllegalStateException(t("등록이 온전하지 않습니다. 다시 등록해 주세요.", "The registration is incomplete. Please register again."));
                phase = "USB 디버깅 확인";
                // The broker ends together with the adb daemon, which without this would stop as soon as wireless debugging goes off.
                if (setting(c, Settings.Global.ADB_ENABLED) != 1) throw new IllegalStateException(t("개발자 옵션에서 USB 디버깅을 켜 두세요. 꺼져 있으면 연결이 유지되지 않습니다.", "Keep USB debugging on in the developer options. The connection does not last while it is off."));
                phase = "와이파이 연결 확인";
                if (!wifi(c)) throw new IllegalStateException(t("와이파이에 연결되어 있지 않습니다.", "Wi-Fi is not connected."));
                phase = "무선 디버깅 켜기";
                if (setting(c, WIRELESS) != 1) {
                    mine = true;
                    synchronized (WIRELESS_LOCK) {
                        Link.prefs.edit().putBoolean("wireless", true).putLong("wirelessAt", System.currentTimeMillis()).commit();
                        Settings.Global.putInt(c.getContentResolver(), WIRELESS, 1);
                    }
                }
                phase = "무선 디버깅 허용 및 접속 포트 찾기";
                final int port = port(c, false);
                phase = "ADB 연결";
                try (Adb a = new Adb(c, port, false)) {
                    note("adb 접속됨");
                    if (Link.prefs.contains("refused")) Link.prefs.edit().remove("refused").apply();
                    if (died) note("끝난 연결 프로그램의 기록: " + last(c, a));
                    died = false;
                    phase = "연결 프로그램 실행";
                    final String said = a.run(c, Adb.Cmd.START_BROKER).trim();
                    note("연결 프로그램 실행" + (said.isEmpty() ? "" : ": " + said));
                    phase = "연결 프로그램 응답 대기";
                    for (int i = 0; i < 50 && !Link.alive(); ++i) Thread.sleep(100);
                    if (!Link.alive()) note("시작되지 않은 연결 프로그램의 기록: " + last(c, a));
                }
                if (!Link.alive()) throw new IllegalStateException(t("연결 프로그램이 시작되지 않았습니다.", "The helper did not start."));
                problem = "";
                note("연결됨");
                return true;
            } catch (Exception e) {
                Log.w(TAG, "start", e);
                recoveryFailed(c, e instanceof Adb.Refused ? "ADB 등록 거부" : phase);
                note("실패: " + chain(e));
                if (e instanceof Adb.Refused) Link.prefs.edit().putInt("refused", Link.prefs.getInt("refused", 0) + 1).apply();
                problem = e instanceof IllegalStateException ? e.getMessage() : e instanceof Adb.Refused ? refused(c) : t("연결하지 못했습니다: ", "Could not connect: ") + e.getMessage();
                return false;
            } finally {
                if (mine && allowed(c)) {
                    synchronized (WIRELESS_LOCK) {
                        Settings.Global.putInt(c.getContentResolver(), WIRELESS, 0);
                        Link.prefs.edit().remove("wireless").remove("wirelessAt").apply();
                    }
                    off = now();
                }
                busy = false;
            }
        }
    }

    /** Through the root service of the maker. After a failure the ordinary way is open again (Vendor.failed). */
    private static boolean vendor(Context c) {
        final boolean asked = Root.run(Vendor.start(c.getApplicationInfo().sourceDir));
        for (int i = 0; asked && i < 100 && !Link.alive(); ++i) SystemClock.sleep(100);
        if (Link.alive()) {
            Link.prefs.edit().putBoolean("vendor", true).apply();
            problem = "";
            note("연결됨 (제조사 루트 서비스)");
            return true;
        }
        Vendor.failed = true;
        recoveryFailed(c, "제조사 루트 서비스");
        note("실패: 제조사 루트 서비스" + (asked ? "로 시작한 연결 프로그램이 응답하지 않음" : "가 요청을 받지 않음"));
        problem = t("이 기기의 루트 서비스로 연결하지 못했습니다. 등록해서 연결해 주세요.", "Could not connect through the root service of this device. Please register instead.");
        return false;
    }

    /**
     * The PC tool woke the app to register. The intent that woke it proves nothing (this activity is exported, so any
     * app can send it), so registration starts only with a token file the tool wrote over adb shell into this app's
     * own external folder, where no other app can write (minSdk 31: scoped storage). What authorizes is being able
     * to write there, which only adb shell and this app can; the random value only makes a stray file unlikely to
     * pass. The token is good for two minutes and one use; whoever claims the file is the one who may use it. A valid token also allows registering again, for a device that
     * forgot our key.
     *
     * Any app can send the wake intent as often as it likes, so wakes are coalesced and the token is looked for at
     * most once every two seconds, backing off to eight after refusals (no token, a stale or a bad one): each look
     * writes enroll-result and a trace line. A wake is delayed, never dropped, and eight seconds is well inside the
     * twenty the PC tool waits for an answer, so its own wake still gets through after a burst of foreign ones.
     */
    private static final Object WAKE_LOCK = new Object();
    private static boolean wakePending, wakeAgain;  // a look is scheduled or running; another wake came while it ran
    private static long wakeNext, wakeLast, wakeWait = 2000;  // earliest next look, last look, current refusal backoff

    static void wakeEnroll(Context c) {
        if (enrolling) return;
        synchronized (WAKE_LOCK) {
            if (wakePending) {
                wakeAgain = true;  // the scheduled look sees the token file as it then is; one running may have passed it
                return;
            }
            if (wakeLast != 0 && now() - wakeLast > 30000) wakeWait = 2000;  // quiet for a while: the backoff is forgotten
            wakePending = true;
        }
        new Thread(() -> {
            for (;;) {
                boolean interrupted = false;
                synchronized (WAKE_LOCK) {
                    while (wakeNext > now()) {
                        try {
                            WAKE_LOCK.wait(wakeNext - now());
                        } catch (InterruptedException e) {
                            interrupted = true;  // restored below: waiting again with the flag set would spin
                        }
                    }
                    wakeAgain = false;  // this look covers every wake up to here
                }
                if (interrupted) Thread.currentThread().interrupt();
                if (enrolling) {  // a registration started meanwhile: leave the token where it is, as a wake then would
                    synchronized (WAKE_LOCK) {
                        wakePending = wakeAgain = false;
                    }
                    return;
                }
                final int port = takeToken(c);
                final boolean again;
                synchronized (WAKE_LOCK) {
                    wakeLast = now();
                    if (port > 0) {
                        wakeWait = 2000;
                        wakeNext = wakeLast + 2000;
                        wakePending = wakeAgain = false;
                        again = false;
                    } else {
                        wakeNext = wakeLast + wakeWait;
                        wakeWait = Math.min(8000, wakeWait * 2);
                        again = wakeAgain;
                        if (!again) wakePending = false;
                    }
                }
                if (port > 0) {
                    enroll(c, port);
                    return;
                }
                if (!again) return;
            }
        }).start();
    }

    /**
     * The port from a fresh token file, or 0. The file is claimed by renaming it aside atomically first, so of two
     * looks racing only one ever reads a token, and a token written in the meantime is not the one removed. The
     * claimed file is removed either way, so a token cannot be used twice. Why it was refused goes into
     * enroll-result next to it, which the PC tool reads over adb shell: without that, the tool would wait two
     * minutes and then blame the system dialog.
     */
    private static int takeToken(Context c) {
        final File dir = c.getExternalFilesDir(null);
        if (dir == null) return 0;
        final Path token = new File(dir, "enroll-token").toPath();
        Path claim = null;
        String why;
        try {
            while (claim == null) {
                final Path aside = new File(dir, "enroll-token.claim-" + UUID.randomUUID()).toPath();
                try {
                    Files.move(token, aside, StandardCopyOption.ATOMIC_MOVE);  // no replacing: the name is ours alone
                    claim = aside;
                } catch (FileAlreadyExistsException ignored) {  // a name already taken: take another
                }
            }
            if (!Files.isRegularFile(claim, LinkOption.NOFOLLOW_LINKS) || Files.size(claim) > 128) {  // a token is 69 bytes; anything else is not ours to read
                why = "bad";
            } else {
                final long age = System.currentTimeMillis() - Files.getLastModifiedTime(claim).toMillis();
                final String[] parts = new String(Files.readAllBytes(claim), StandardCharsets.UTF_8).trim().split(" ");
                if (!Files.deleteIfExists(claim)) why = "undeletable";
                else if (age < 0 || age > 120000) why = "stale";
                else if (parts.length != 2 || !parts[1].matches("[0-9a-f]{64}") || !parts[0].matches("[0-9]{1,5}")) why = "bad";
                else {
                    final int port = Integer.parseInt(parts[0]);
                    if (port > 0 && port < 65536) {
                        result(dir, "started");
                        return port;
                    }
                    why = "bad";
                }
            }
        } catch (NoSuchFileException e) {
            why = "no-token";
        } catch (Exception e) {
            why = "error " + chain(e);
        } finally {
            if (claim != null) {
                try {
                    Files.deleteIfExists(claim);
                } catch (Exception e) {
                    Log.w(TAG, "enroll-token claim", e);
                }
            }
        }
        note("등록 토큰 거절: " + why);
        result(dir, why);
        return 0;
    }

    /** Written aside and renamed over enroll-result, so the PC tool polling it never reads a half-written or empty file. */
    private static void result(File dir, String s) {
        final Path tmp = new File(dir, "enroll-result.tmp-" + UUID.randomUUID()).toPath();
        try {
            Files.write(tmp, s.getBytes(StandardCharsets.UTF_8));
            final Path to = new File(dir, "enroll-result").toPath();
            try {
                Files.move(tmp, to, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } catch (AtomicMoveNotSupportedException e) {
                Files.move(tmp, to, StandardCopyOption.REPLACE_EXISTING);  // same folder: still a rename, not a rewrite
            }
        } catch (Exception e) {
            Log.w(TAG, "enroll-result", e);
        } finally {
            try {
                Files.deleteIfExists(tmp);
            } catch (Exception ignored) {
            }
        }
    }

    /**
     * Makes the app's external folder, so that the PC tool writes its token into a folder the app owns. A folder made
     * first by the shell (mkdir -p) may end up as the shell's, and then the app could not delete the token.
     */
    static void prepareFolder(Context c) {
        new Thread(() -> c.getExternalFilesDir(null)).start();
    }

    /**
     * On a device that is already registered, the daemon restart of the PC tool ends the broker, and the automatic
     * connection that follows switches wireless debugging on and off again just before the registration asks. The
     * system then reconnects to the daemon and forgets a question put in that moment: the user's "allow" arrives
     * for an unknown prompt and is dropped (seen on a Nova). So the question waits until that has settled.
     */
    private static void settle() {
        final long since = now() - off;
        if (off == 0 || since >= 3000) return;
        note("무선 디버깅을 막 껐으므로 " + (3000 - since) + "ms 기다림");
        try {
            Thread.sleep(3000 - since);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    /** Once, with the help of a PC (start.py --auto): the daemon listens on `port` and asks the user about our key. */
    static void enroll(Context c, int port) {
        // The PC has just restarted the daemon. A broker that ran ended with it, and then we are already connecting again: that gives way.
        // Claimed before the long lock below, so a second request cannot slip in while the first waits for it.
        synchronized (LOCK) {
            if (enrolling) return;
            enrolling = true;
        }
        synchronized (Starter.class) {
            busy = true;
            step = t("화면에 뜬 창에서 '항상 허용'을 선택하세요.", "Choose 'Always allow' in the window on the screen.");
            begin("등록 시작");
            settle();
            try (Adb a = new Adb(c, port, true)) {
                note("기기가 열쇠를 허용함");
                register(c, a, true);
                problem = "";
                note("등록됨");
                Link.again();
            } catch (Exception e) {
                Log.w(TAG, "enroll", e);
                note("실패: " + chain(e));
                problem = t("등록하지 못했습니다: ", "Could not register: ") + e.getMessage();
            } finally {
                busy = enrolling = false;
                step = "";
                if (!Link.alive()) schedule(c);
            }
        }
    }

    /** With a key the daemon now trusts: the setting permission the reconnection after a reboot needs, and the mark. */
    private static void register(Context c, Adb a, boolean pc) throws Exception {
        final String said = a.run(c, Adb.Cmd.GRANT_SETTINGS).trim();
        if (!allowed(c)) {
            note("권한 거부: " + said.substring(0, Math.min(300, said.length())));
            if (pc) a.run(c, Adb.Cmd.MARK_REFUSED);
            throw new IllegalStateException(t("기기가 권한을 주지 않았습니다. 개발자 옵션에서 'USB 디버깅(보안 설정)'이나 '권한 모니터링 사용 안 함'이 있으면 켜고 다시 등록하세요.", "The device did not give the permission. If the developer options have 'USB debugging (Security settings)' or 'Disable permission monitoring', turn it on and register again."));
        }
        Link.prefs.edit().putBoolean("enrolled", true).putLong("enrolledAt", System.currentTimeMillis()).remove("refused").remove("revokePending").commit();
        if (pc) a.run(c, Adb.Cmd.MARK_ENROLLED);
    }

    /** Set when a registration without a PC has just finished. Wireless debugging the app itself had switched on is off again by then; the user's own is left as they left it. */
    static volatile boolean paired;

    /**
     * Registration without a PC: the user opened "pair device with pairing code" in wireless debugging and typed its
     * code into PairActivity, which is not exported, so only that screen can start this. Pairing makes the daemon
     * trust our key; then the same TLS connection as after a reboot grants the setting permission and starts the
     * broker. No port is opened to the network beyond what wireless debugging itself has open. The code is not kept or logged.
     */
    static void pair(Context c, int pairPort, String code) {
        synchronized (LOCK) {
            if (enrolling) return;
            enrolling = true;
        }
        synchronized (Starter.class) {
            busy = true;
            paired = false;
            boolean done = false;
            step = t("페어링하는 중입니다. 무선 디버깅의 페어링 창을 닫지 마세요.", "Pairing. Do not close the pairing window under Wireless debugging.");
            begin("PC 없이 등록 시작");
            try {
                if (setting(c, Settings.Global.ADB_ENABLED) != 1) throw new IllegalStateException(t("개발자 옵션에서 USB 디버깅을 켜 두세요. 꺼져 있으면 연결이 유지되지 않습니다.", "Keep USB debugging on in the developer options. The connection does not last while it is off."));
                if (setting(c, WIRELESS) != 1) throw new IllegalStateException(t("무선 디버깅이 꺼져 있습니다. 켜고 '페어링 코드로 기기 페어링'을 연 채로 다시 하세요.", "Wireless debugging is off. Turn it on and try again with 'Pair device with pairing code' open."));
                Adb.pair(c, pairPort, code);
                note("페어링됨");
                step = t("등록하는 중입니다.", "Registering.");
                try (Adb a = new Adb(c, port(c, true), false)) {
                    note("adb 접속됨");
                    register(c, a, false);
                    note("등록됨");
                    if (!Link.alive()) {
                        final String said = a.run(c, Adb.Cmd.START_BROKER).trim();
                        note("연결 프로그램 실행" + (said.isEmpty() ? "" : ": " + said));
                        for (int i = 0; i < 50 && !Link.alive(); ++i) Thread.sleep(100);
                        if (!Link.alive()) note("시작되지 않은 연결 프로그램의 기록: " + last(c, a));
                    }
                }
                problem = Link.alive() ? "" : t("등록은 했지만 연결 프로그램이 시작되지 않았습니다. '지금 연결'을 눌러 보세요.", "Registered, but the helper did not start. Try 'Connect now'.");
                paired = done = true;
                Link.again();
            } catch (Pairing.WrongCode e) {
                note("페어링 실패: 코드가 다르거나 창이 닫힘");
                problem = t("코드가 맞지 않거나 페어링 창이 닫혔습니다. 무선 디버깅에서 '페어링 코드로 기기 페어링'을 다시 열고 새 코드를 넣어 주세요.", "The code is wrong or the pairing window was closed. Open 'Pair device with pairing code' under Wireless debugging again and enter the new code.");
            } catch (Exception e) {
                Log.w(TAG, "pair", e);
                note("실패: " + chain(e));
                problem = e instanceof IllegalStateException ? e.getMessage() : t("등록하지 못했습니다: ", "Could not register: ") + e.getMessage();
            } finally {
                busy = enrolling = false;
                step = "";
                // Here, not in the screens that call pair(): the code may have come through the notification, whose
                // path has no button for it. Still under Starter.class, so no reconnection is switching it meanwhile.
                if (done) wirelessOffIfOurs(c);
            }
        }
    }

    /**
     * After a registration without a PC: wireless debugging off again, but only the one the app itself switched on
     * (the "wireless" mark start() leaves, e.g. when an attempt was ended in the middle and the user then paired).
     * What the user switched on themselves to pair has no mark and stays on; the button on the done screen is
     * theirs to press. `paired` stays set: both callers read it after pair() to tell success from failure.
     */
    private static void wirelessOffIfOurs(Context c) {
        synchronized (WIRELESS_LOCK) {
            try {
                if (!Link.prefs.getBoolean("wireless", false)) return;
                if (setting(c, WIRELESS) == 1) {
                    if (!allowed(c)) return;  // cannot switch it: the mark stays, so tidyWireless() can still clean up
                    Settings.Global.putInt(c.getContentResolver(), WIRELESS, 0);
                    off = now();
                    note("등록 뒤 앱이 켰던 무선 디버깅을 끔");
                }
                Link.prefs.edit().remove("wireless").remove("wirelessAt").apply();
            } catch (RuntimeException e) {  // the registration itself succeeded; failing to switch off must not undo that report
                Log.w(TAG, "wirelessOffIfOurs", e);
            }
        }
    }

    /** Wireless debugging off, once a registration without a PC no longer needs it: the broker keeps running on USB debugging. */
    static void wirelessOff(Context c) {
        synchronized (WIRELESS_LOCK) {
            if (busy || !allowed(c)) return;
            Settings.Global.putInt(c.getContentResolver(), WIRELESS, 0);
            off = now();
            paired = false;
            note("등록 뒤 무선 디버깅을 끔");
        }
    }

    private static String last(Context c, Adb a) throws Exception {
        final String s = a.run(c, Adb.Cmd.BROKER_LOG).trim();
        return s.substring(Math.max(0, s.length() - 900));
    }

    private static String refused(Context c) {
        final long until = expires(c);
        return t("기기가 이 앱의 등록을 지웠습니다. ", "The device removed this app's registration. ") + (until > 0 && until <= System.currentTimeMillis() ? t("안드로이드는 등록한 지 7일이 지나면 스스로 지웁니다. 다시 등록한 뒤 개발자 옵션에서 'adb 승인 시간 제한 사용 중지'를 켜 두세요.", "Android does so 7 days after registering. Register again, then turn on 'Disable adb authorization timeout' in the developer options.")
                : t("다시 등록해 주세요.", "Please register again."));
    }

    /**
     * The broker ended by itself. True when it was right after we switched wireless debugging off: some systems may end it with that.
     * `hung`: it had stopped answering, which is already written down, and ends now because a new one replaces it. That
     * must not turn the record into an ordinary end.
     */
    static boolean ended(Context c, long lived, boolean hung) {
        died = true;
        if (!enrolled() && !Vendor.known()) problem = lost();
        final boolean ours = off != 0 && now() - off < 5000;
        if (!hung) recordDrop(c, lived, ours ? "연결 프로그램 종료 (무선 디버깅을 끈 직후)" : "연결 프로그램 종료");
        note("연결 프로그램이 " + lived / 1000 + "초 만에 끝남" + (hung ? ", 응답이 없던 것" : "") + (ours ? ", 무선 디버깅을 끈 직후" : "") + ", " + usb(c));
        return ours;
    }

    /** Only observed loss, not a failed attempt to reconnect; a missing reply does not establish why it hung. */
    static void unresponsive(Context c) {
        recordDrop(c, -1, "연결 프로그램 응답 없음");
    }

    private static void recordDrop(Context c, long lived, String why) {
        final long at = System.currentTimeMillis();
        Link.prefs.edit().putLong("droppedAt", at).putLong("droppedAfter", lived)
                .putString("droppedWhy", why).putString("droppedTransport", transport(c)).apply();
    }

    private static void recoveryFailed(Context c, String phase) {
        final long at = System.currentTimeMillis();
        Link.prefs.edit().putLong("recoveryFailedAt", at).putString("recoveryFailedPhase", phase)
                .putString("recoveryFailedTransport", transport(c)).apply();
    }

    /** Snapshot only the transport/USB flags at the event; never retain the network name, address, or exception message. */
    private static String transport(Context c) {
        String w = "모름", a = "모름", d = "모름", u = "USB 상태 모름";
        try { w = wifi(c) ? "연결됨" : "없음"; } catch (RuntimeException ignored) { }
        try { a = Integer.toString(setting(c, Settings.Global.ADB_ENABLED)); } catch (RuntimeException ignored) { }
        try { d = Integer.toString(setting(c, WIRELESS)); } catch (RuntimeException ignored) { }
        try { u = usb(c); } catch (RuntimeException ignored) { }
        return "와이파이: " + w + ", USB 디버깅: " + a + ", 무선 디버깅: " + d + ", " + u;
    }

    /** The adb daemon restarts, and the broker ends with it, when the USB mode changes: worth knowing after a drop. */
    private static String usb(Context c) {
        final Intent i = c.registerReceiver(null, new IntentFilter("android.hardware.usb.action.USB_STATE"));
        if (i == null) return "USB 상태 모름";
        final StringBuilder b = new StringBuilder(i.getBooleanExtra("connected", false) ? "USB 연결됨" : "USB 안 꽂힘");
        for (String f : new String[]{"adb", "mtp", "ptp", "rndis", "midi", "accessory", "ncm"}) if (i.getBooleanExtra(f, false)) b.append(' ').append(f);
        return b.toString();
    }

    // ---- telling the user, who is in a game and not in this app ----

    private static final String DROP_CHANNEL = "link";
    private static final int DROP_ID = 37;

    /** The connection is gone and does not come back by itself (now). Only for someone who has the interpolation on. */
    static void tellDropped(Context c) {
        if (Link.alive() || busy || Link.mode() == Broker.OFF || !PairNotice.allowed(c)) return;
        final NotificationManager m = c.getSystemService(NotificationManager.class);
        final NotificationChannel h = new NotificationChannel(DROP_CHANNEL, t("연결 끊김", "Connection lost"), NotificationManager.IMPORTANCE_DEFAULT);
        h.setSound(null, null);
        m.createNotificationChannel(h);
        final RecoveryStep next = Recovery.step(c);
        final String why = next == RecoveryStep.WIFI ? (Link.auto() ? t("등록은 유지됩니다. 와이파이에 연결되면 다시 시도합니다.", "The registration is kept. It will try again once Wi-Fi is connected.") : t("자동 연결이 꺼져 있습니다. 와이파이에 연결한 뒤 직접 다시 연결하세요.", "Automatic connection is off. Connect to Wi-Fi, then connect again yourself."))
                : problem.isEmpty() ? t("앱을 열어 연결 상태를 확인하세요.", "Open the app to check the connection.") : problem;
        m.notify(DROP_ID, new Notification.Builder(c, DROP_CHANNEL).setSmallIcon(PairNotice.icon(c)).setContentTitle(t("보간 연결이 끊겼습니다", "Frame interpolation lost its connection")).setContentText(why)
                .setStyle(new Notification.BigTextStyle().bigText(why)).setAutoCancel(true).setOnlyAlertOnce(true).setCategory(Notification.CATEGORY_STATUS)
                .addAction(new Notification.Action.Builder(null, next.label(), PendingIntent.getActivity(c, 1,
                        new Intent(c, Recovery.class), PendingIntent.FLAG_IMMUTABLE)).build())
                .setContentIntent(PendingIntent.getActivity(c, 0, new Intent(c, MainActivity.class), PendingIntent.FLAG_IMMUTABLE)).build());
    }

    static void tellConnected(Context c) {
        c.getSystemService(NotificationManager.class).cancel(DROP_ID);
    }

    static boolean allowed(Context c) {
        return c.checkSelfPermission(Manifest.permission.WRITE_SECURE_SETTINGS) == PackageManager.PERMISSION_GRANTED;
    }

    /** Takes the registration back. What runs now goes on until the device is switched off. */
    static void withdraw(Context c) {
        synchronized (Starter.class) {
            c.getSystemService(JobScheduler.class).cancel(1);
            try {
                // The key stays: registering again then uses the same entry in the device's list of paired devices
                // instead of adding another one each time. Nothing uses it while not registered; forgetKey() deletes it.
                if (Link.prefs.getBoolean("wireless", false) && allowed(c)) Settings.Global.putInt(c.getContentResolver(), WIRELESS, 0);
                Link.prefs.edit().remove("wireless").remove("wirelessAt").remove("enrolled").remove("enrolledAt").remove("refused").commit();
                problem = "";
                // Only the broker can take the permissions back. If it is not running now, the mark stays and the
                // next broker to connect is asked (Link.tidy), instead of the permissions staying for good.
                Link.markRevoke();
                Link.tidy(c);
            } catch (Exception e) {
                Log.w(TAG, "withdraw", e);
                problem = t("등록을 해제하지 못했습니다: ", "Could not unregister: ") + e.getMessage();
            }
        }
    }

    /**
     * Deletes the app's key, for a user who wants the device to stop trusting this app altogether. Only while nothing
     * is registered: the entry in the device's list of paired devices is the user's to remove, since the app has no
     * way to do that. Without the key that entry is worth nothing.
     */
    static void forgetKey(Context c) {
        synchronized (Starter.class) {
            if (enrolled()) {
                problem = t("먼저 자동 연결 등록을 해제하세요.", "Unregister automatic connection first.");
                return;
            }
            try {
                Adb.forget(c);
                problem = "";
            } catch (Exception e) {
                Log.w(TAG, "forgetKey", e);
                problem = t("열쇠를 지우지 못했습니다: ", "Could not delete the key: ") + e.getMessage();
            }
        }
    }

    /**
     * Checked when the app opens: permissions left over from a withdrawn registration go back as soon as a broker is
     * there to take them. A registration that is in place wins over a leftover mark, so this can never take the
     * permissions away from the automatic reconnection that needs them. Without a broker the mark simply stays
     * until the next one connects (Link.tidy); the app cannot start a broker by itself once the key is gone.
     */
    static void checkRevoke(Context c) {
        if (enrolled()) {
            if (Link.prefs.getBoolean("revokePending", false)) Link.prefs.edit().remove("revokePending").apply();
            return;
        }
        if (!Link.prefs.getBoolean("revokePending", false) || !revoking.compareAndSet(false, true)) return;
        new Thread(() -> {  // asking the broker blocks; one at a time, however often the app comes to the front
            try {
                Link.tidy(c);
            } finally {
                revoking.set(false);
            }
        }).start();
    }

    /** For a path inside a shell command: the system picks the path, but a space in it must not break the command. */
    static String quoted(String path) {
        return "'" + path.replace("'", "'\\''") + "'";
    }

    static boolean wifi(Context c) {
        ConnectivityManager m = c.getSystemService(ConnectivityManager.class);
        for (Network n : m.getAllNetworks()) {
            NetworkCapabilities k = m.getNetworkCapabilities(n);
            if (k != null && k.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) return true;
        }
        return false;
    }

    /**
     * Wireless debugging picks a new port every time and announces it on the network. Other devices may do so too, and old announcements live on for a while,
     * so what we hear is tried here. Not every device lets us hear it: after a few seconds we look for the port ourselves.
     */
    private static int port(Context c, boolean registering) throws Exception {
        final NsdManager m = c.getSystemService(NsdManager.class);
        final LinkedBlockingQueue<NsdServiceInfo> found = new LinkedBlockingQueue<>(), resolved = new LinkedBlockingQueue<>();
        NsdManager.DiscoveryListener l = new NsdManager.DiscoveryListener() {
            @Override public void onServiceFound(NsdServiceInfo i) { found.add(i); }
            @Override public void onServiceLost(NsdServiceInfo i) { }
            @Override public void onDiscoveryStarted(String t) { }
            @Override public void onDiscoveryStopped(String t) { }
            @Override public void onStartDiscoveryFailed(String t, int e) { note("알림 듣기 실패 " + e); }
            @Override public void onStopDiscoveryFailed(String t, int e) { }
        };
        try {
            m.discoverServices("_adb-tls-connect._tcp", NsdManager.PROTOCOL_DNS_SD, l);
        } catch (RuntimeException e) {
            note("알림 듣기 실패 " + chain(e));
        }
        try {
            long on = 0, look = 0;  // since when wireless debugging is on, when to look for the port ourselves
            for (final long start = now(); ; ) {
                if (enrolling && !registering) throw new IllegalStateException(t("등록을 먼저 합니다.", "Registering first."));
                if (setting(c, WIRELESS) != 1) {  // the system takes it back while it asks about this network, and where it does not allow it
                    if (on != 0 || step.isEmpty()) note("시스템이 무선 디버깅을 아직 켜 주지 않음");
                    on = 0;
                    step = t("화면에 무선 디버깅을 허용할지 묻는 창이 있으면 '항상 허용'을 선택하세요.", "If a window asks whether to allow wireless debugging, choose 'Always allow'.");
                    if (now() - start > 45000) throw new IllegalStateException(t("기기가 무선 디버깅을 켜 주지 않았습니다. 개발자 옵션에서 '무선 디버깅'을 직접 켜고, 묻는 창에서 '항상 허용'을 선택한 뒤 '지금 연결'을 누르세요.", "The device did not turn wireless debugging on. Turn 'Wireless debugging' on yourself in the developer options, choose 'Always allow' in the window that asks, then press 'Connect now'."));
                } else if (on == 0) {
                    note("무선 디버깅 켜짐");
                    on = now();
                    look = on + 4000;
                    step = "";
                } else if (now() > look) {
                    final int p = Adb.scan();
                    note("포트 직접 찾기: " + (p > 0 ? "찾음" : "없음"));
                    if (p > 0) return p;
                    look = now() + 4000;
                }
                if (on != 0 && now() - on > 25000) throw new IllegalStateException(t("무선 디버깅은 켜졌지만 접속할 곳을 찾지 못했습니다. 무선 디버깅을 껐다 켜거나 기기를 다시 시작해 보세요.", "Wireless debugging is on, but the address to connect to was not found. Turn wireless debugging off and on, or restart the device."));
                final NsdServiceInfo i = found.poll(500, TimeUnit.MILLISECONDS);
                if (i == null) continue;
                m.resolveService(i, new NsdManager.ResolveListener() {
                    @Override public void onResolveFailed(NsdServiceInfo x, int e) { }
                    @Override public void onServiceResolved(NsdServiceInfo x) { resolved.add(x); }
                });
                final NsdServiceInfo r = resolved.poll(3, TimeUnit.SECONDS);
                if (r != null && Adb.listens(r.getPort())) {
                    note("알림으로 포트 찾음");
                    return r.getPort();
                }
                if (r != null) Thread.sleep(300);
                found.add(i);  // try again
            }
        } finally {
            step = "";
            try {
                m.stopServiceDiscovery(l);
            } catch (RuntimeException ignored) {  // it never started
            }
        }
    }

    private static long now() {
        return SystemClock.elapsedRealtime();
    }

    static int setting(Context c, String name) {
        return Settings.Global.getInt(c.getContentResolver(), name, 0);
    }

    // ---- for the user to pass on when it does not work ----

    /** What the last attempts did. Nothing about the network or the user goes in here. */
    static void note(String s) {
        Log.i(TAG, s);
        synchronized (LOCK) {  // not the lock of start(), which is held for long
            if (began == 0) began = now();  // the app has just started
            final String all = Link.prefs.getString("trace", "") + String.format(Locale.ROOT, "%6.1f초 %s\n", (now() - began) / 1000., s);
            Link.prefs.edit().putString("trace", all.length() <= 5000 ? all : all.substring(all.indexOf('\n', all.length() - 5000) + 1)).apply();
        }
    }

    private static void begin(String s) {
        began = now();
        note(s + " (" + new SimpleDateFormat("MM-dd HH:mm:ss", Locale.ROOT).format(new Date()) + ")");
    }

    static String chain(Throwable e) {
        final StringBuilder b = new StringBuilder();
        for (int i = 0; e != null && i < 5; e = e.getCause(), ++i) b.append(i == 0 ? "" : " ← ").append(e.getClass().getSimpleName()).append(": ").append(e.getMessage());
        return b.toString();
    }

    static final String LAST = "\n기록(오래된 것부터):\n";

    static String report(Context c) {
        String version = "?";
        try {
            version = c.getPackageManager().getPackageInfo(Broker.PKG, 0).versionName;
        } catch (PackageManager.NameNotFoundException ignored) {  // it is this app
        }
        final Bundle s = Link.status();
        final PowerManager power = c.getSystemService(PowerManager.class);
        final String log = Link.log();
        return "프레임 보간 " + (Which.AYN ? "AYN " : Which.OWN ? "베타 " : "") + version
                + "\n기기: " + Build.MANUFACTURER + " " + Build.MODEL + " (" + Build.SOC_MANUFACTURER + " " + Build.SOC_MODEL + ")"
                + "\nAndroid " + Build.VERSION.RELEASE + ", " + Build.DISPLAY
                + "\n연결: " + (s != null ? "됨" : "안 됨") + ", 등록: " + (enrolled() ? "함" : "안 함") + ", 제조사 루트 서비스: " + (!Root.there() ? "없음" : Vendor.failed ? "실패" : Vendor.known() ? "사용" : "있음") + ", 설정 변경 권한: " + (allowed(c) ? "있음" : "없음")
                + "\nUSB 디버깅: " + setting(c, Settings.Global.ADB_ENABLED) + ", 무선 디버깅: " + setting(c, WIRELESS) + ", 와이파이: " + (wifi(c) ? "연결됨" : "없음")
                + "\n등록 만료: " + expiry(c) + ", 현재 " + usb(c)
                + "\n마지막 관찰된 끊김: " + dropped() + eventTransport("droppedTransport")
                + "\n마지막 연결 시도 실패: " + lastRecoveryFailure() + eventTransport("recoveryFailedTransport")
                + "\n화면: " + screens(c)
                + "\n설정: " + new String[]{"끄기", "항상 켜기", "선택한 게임 " + Link.games().size() + "개"}[Link.mode()] + on("자동 연결", Link.auto())
                + ", 표시창 " + new String[]{"끔", "자세히", "간단히"}[Link.window()]
                + "\n엔진 설정: " + chosen()
                + "\n엔진 번호: " + Packs.number() + (Packs.pack == null ? ", 앱에 든 것" : (Packs.foreign() ? "\n직접 만든 엔진: " : Packs.trying() ? "\n시험 엔진: " : "\n받은 엔진: ") + Packs.pack.name + " (" + Packs.pack.id + ")" + (s != null && s.getString("engine", "").isEmpty() ? ", 쓰이지 않음" : ""))
                + (Packs.problem.isEmpty() ? "" : "\n엔진 문제: " + Packs.problem)
                + (Update.why.isEmpty() ? "" : "\n업데이트 확인 실패: " + Update.why)
                + "\n배터리 최적화: " + (power.isIgnoringBatteryOptimizations(Broker.PKG) ? "제외됨" : "적용") + ", 절전 모드: " + (power.isPowerSaveMode() ? "켜짐" : "꺼짐") + ", 발열 단계: " + power.getCurrentThermalStatus()
                + ends(c)
                + (problem.isEmpty() ? "" : "\n문제: " + problem)
                + (s == null || s.getString("message", "").isEmpty() ? "" : "\n보간: " + s.getString("message"))
                + (s == null || s.getString("stat", "").isEmpty() ? "" : "\n" + s.getString("stat"))
                + (s == null || s.getString("session", "").isEmpty() ? "" : "\n" + s.getString("session"))
                + "\n열쇠: " + (enrolled() ? Adb.tryKey(c) : "-")
                + LAST + (log.isEmpty() ? "" : "[연결 프로그램]\n" + log + (log.endsWith("\n") ? "" : "\n")) + "[연결 시도]\n" + Link.prefs.getString("trace", "없음");
    }

    static String expiry(Context c) {
        if (!enrolled()) return "-";
        final long until = expires(c);
        return until == 0 ? "없음" : until < 0 ? "모름" : Policy.daysLeft(until, System.currentTimeMillis()) + "일 남음";
    }

    /** When the connection was last lost, and how long it had held. */
    static String dropped() {
        final long at = Link.prefs.getLong("droppedAt", 0), lived = Link.prefs.getLong("droppedAfter", 0), after = lived / 60000;
        if (at == 0) return "없음";
        final String why = Link.prefs.getString("droppedWhy", "");
        return eventTime(at) + (why.isEmpty() ? "" : " " + why) + (lived < 0 ? "" :
                " (" + (after >= 60 ? after / 60 + t("시간 ", " h ") : "") + (after == 0 ? lived / 1000 + t("초", " s") : after % 60 + t("분", " min")) + t(" 만에)", " after connecting)"));
    }

    static String lastRecoveryFailure() {
        final long at = Link.prefs.getLong("recoveryFailedAt", 0);
        return at == 0 ? "없음" : eventTime(at) + " " + Link.prefs.getString("recoveryFailedPhase", "단계 모름");
    }

    private static String eventTime(long at) {
        return new SimpleDateFormat("MM-dd HH:mm:ss", Locale.ROOT).format(new Date(at));
    }

    private static String eventTransport(String key) {
        final String state = Link.prefs.getString(key, "");
        return state.isEmpty() ? "" : " [" + state + "]";
    }

    /** What the engine is told, in its own words. */
    private static String chosen() {
        final Choices c = Packs.choices();
        final java.util.Set<String> off = c.muted(Link::kept).keySet();
        final StringBuilder b = new StringBuilder();
        for (Choices.Item i : c.items) {
            if (i.heading() || !c.offered(i)) continue;
            final String v = c.value(i.key, Link::kept);
            String said = v.equals("1") ? " 켬" : " 끔";
            for (Choices.Item o : i.options) if (o.key.equals(v)) said = o.korean;
            b.append(b.length() == 0 ? "" : ", ").append(i.korean).append(said).append(off.contains(i.key) && v.equals("1") ? "(지금은 적용 안 됨)" : "");
        }
        return b.toString();
    }

    private static String on(String name, boolean v) {
        return ", " + name + " " + (v ? "켬" : "끔");
    }

    private static String screens(Context c) {
        final StringBuilder b = new StringBuilder();
        for (Display d : c.getSystemService(DisplayManager.class).getDisplays()) {
            final Display.Mode m = d.getMode();
            final TreeSet<Integer> rates = new TreeSet<>();
            for (Display.Mode x : d.getSupportedModes()) rates.add(Math.round(x.getRefreshRate()));
            b.append(b.length() == 0 ? "" : " / ").append(m.getPhysicalWidth()).append('x').append(m.getPhysicalHeight()).append(' ').append(Math.round(m.getRefreshRate())).append("Hz (가능 ").append(rates).append(')');
        }
        return b.toString();
    }

    /** How the app itself ended lately: some systems end apps in the background. */
    private static String ends(Context c) {
        final StringBuilder b = new StringBuilder();
        for (ApplicationExitInfo i : c.getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(null, 0, 3))
            b.append("\n앱 종료: ").append(new SimpleDateFormat("MM-dd HH:mm:ss", Locale.ROOT).format(new Date(i.getTimestamp()))).append(" 이유 ").append(i.getReason()).append(" ").append(i.getDescription());
        return b.toString();
    }
}
