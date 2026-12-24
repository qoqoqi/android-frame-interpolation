package local.fg.control;

import static local.fg.control.Lang.t;

import android.Manifest;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.RemoteInput;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.drawable.Icon;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.SystemClock;

/**
 * Takes the pairing code from a notification. The system's pairing dialog goes away as soon as the settings lose the
 * front (WirelessDebuggingFragment.onPause), which on a device with one screen means: whenever this app is opened to
 * type the code. The notification shade leaves the settings where they are, so the code is typed there.
 *
 * While the user is in the settings this service keeps the app awake and listens for the dialog. When it opens, the
 * notification comes up over it with the field, so there is nothing to look for. The receiver is not exported and only
 * reads the code from the notification's own input field.
 */
public final class PairNotice extends Service {
    private static final String CHANNEL = "pair", KEY = "code", STOP = "stop";
    private static final int ID = 36;
    static volatile boolean waiting;  // from the start of the entry until it worked or was given up
    static volatile int port;         // of the open dialog, 0 while there is none
    private final Handler main = new Handler(Looper.getMainLooper());
    private PairFinder finder;

    static boolean allowed(Context c) {
        return (Build.VERSION.SDK_INT < 33 || c.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED)
                && c.getSystemService(NotificationManager.class).areNotificationsEnabled();
    }

    /** From a screen of this app, just before it opens the settings. */
    static void begin(Context c) {
        waiting = true;
        try {
            c.startForegroundService(new Intent(c, PairNotice.class));
        } catch (RuntimeException e) {  // a system that does not allow it: the notification alone does, only without coming up by itself
            Starter.note("페어링 대기 서비스 실패: " + Starter.chain(e));
            show(c, ask(c));
        }
    }

    static void end(Context c) {
        waiting = false;
        c.stopService(new Intent(c, PairNotice.class));
        c.getSystemService(NotificationManager.class).cancel(ID);
    }

    @Override
    public int onStartCommand(Intent i, int flags, int id) {
        startForeground(ID, ask(this));
        if (finder == null) {
            finder = new PairFinder(this, p -> {
                port = p;
                // a new dialog has a new port and a new code; the field comes up over it
                if (p > 0 && waiting && !Starter.busy) show(this, build(this, t("페어링 창을 찾았습니다", "Found the pairing window"), t("창에 보이는 6자리 코드를 여기에 넣으세요. 창은 닫지 마세요.", "Enter the 6-digit code from the window here. Do not close the window."), true));
            });
            finder.start();
            main.postDelayed(this::stopSelf, 10 * 60 * 1000);  // forgotten: the notification stays, listening ends
        }
        return START_NOT_STICKY;
    }

    /** Android 14 and later end this kind of service after about three minutes. The field stays; the dialog is then looked for when the code arrives. */
    @Override
    public void onTimeout(int id) {
        stopSelf();
    }

    @Override
    public void onDestroy() {
        main.removeCallbacksAndMessages(null);
        if (finder != null) finder.stop();
        port = 0;
        stopForeground(waiting ? STOP_FOREGROUND_DETACH : STOP_FOREGROUND_REMOVE);
    }

    @Override
    public IBinder onBind(Intent i) {
        return null;
    }

    static Icon icon(Context c) {
        final int icon = c.getResources().getIdentifier("tile", "drawable", c.getPackageName());
        return Icon.createWithResource(c, icon != 0 ? icon : android.R.drawable.ic_dialog_info);
    }

    private static Notification ask(Context c) {
        return build(c, t("페어링 창을 기다리는 중입니다", "Waiting for the pairing window"), t("무선 디버깅 화면에서 '페어링 코드로 기기 페어링'을 누르고, 창에 보이는 6자리 코드를 여기에 넣으세요.", "Under Wireless debugging, press 'Pair device with pairing code' and enter the 6-digit code from the window here."), true);
    }

    private static Notification build(Context c, String title, String text, boolean input) {
        final NotificationManager nm = c.getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, t("PC 없이 등록", "Registering without a PC"), NotificationManager.IMPORTANCE_HIGH));
        final Notification.Builder b = new Notification.Builder(c, CHANNEL)
                .setSmallIcon(icon(c))
                .setContentTitle(title)
                .setContentText(text)
                .setStyle(new Notification.BigTextStyle().bigText(text))
                .setOngoing(input)
                .setAutoCancel(!input)
                .setCategory(Notification.CATEGORY_STATUS);
        if (Build.VERSION.SDK_INT >= 31) b.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        if (input) {
            // mutable, so the system can put the typed text in; the intent names this app's own receiver
            final PendingIntent pi = PendingIntent.getBroadcast(c, 0, new Intent(c, Reply.class), PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
            b.addAction(new Notification.Action.Builder(Icon.createWithResource(c, android.R.drawable.ic_menu_send), t("코드 입력", "Enter code"), pi)
                    .addRemoteInput(new RemoteInput.Builder(KEY).setLabel(t("6자리 코드", "6-digit code")).build()).build());
            b.addAction(new Notification.Action.Builder(null, t("그만두기", "Stop"), PendingIntent.getBroadcast(c, 1, new Intent(c, Reply.class).setAction(STOP), PendingIntent.FLAG_IMMUTABLE)).build());
        } else {
            // not back to the pairing screen: the first one says what to do next
            b.setContentIntent(PendingIntent.getActivity(c, 2, new Intent(c, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP), PendingIntent.FLAG_IMMUTABLE));
        }
        return b.build();
    }

    private static void show(Context c, Notification n) {
        c.getSystemService(NotificationManager.class).notify(ID, n);
    }

    private static void post(Context c, String title, String text, boolean input) {
        show(c, build(c, title, text, input));
    }

    /** The port of this device's own open pairing dialog, 0 when none is announced within the time. Not on the main thread. */
    static int findPort(Context c, long millis) {
        if (port > 0) return port;
        final int[] got = {0};
        final PairFinder f = new PairFinder(c, p -> got[0] = p > 0 ? p : got[0]);
        c.getMainExecutor().execute(f::start);
        for (final long end = SystemClock.elapsedRealtime() + millis; got[0] == 0 && port == 0 && SystemClock.elapsedRealtime() < end; ) SystemClock.sleep(100);
        c.getMainExecutor().execute(f::stop);
        return got[0] != 0 ? got[0] : port;
    }

    /** The code typed into the notification. Not exported: only this app's own notification can reach it. */
    public static class Reply extends BroadcastReceiver {
        @Override
        public void onReceive(Context c, Intent i) {
            final Context app = c.getApplicationContext();
            if (STOP.equals(i.getAction())) {
                end(app);
                return;
            }
            final Bundle r = RemoteInput.getResultsFromIntent(i);
            final CharSequence said = r == null ? null : r.getCharSequence(KEY);
            final String[] typed = Policy.typed(said == null ? null : said.toString());
            if (typed == null) {
                post(app, t("코드를 다시 넣으세요", "Enter the code again"), t("창에 보이는 6자리 숫자를 넣으세요.", "Enter the 6 digits shown in the window."), true);
                return;
            }
            post(app, t("등록하는 중입니다", "Registering"), t("페어링 창을 닫지 마세요.", "Do not close the pairing window."), false);
            // Not tied to this broadcast, which must end within seconds; the pairing runs as it does from the screen.
            new Thread(() -> {
                final int at = typed[1].isEmpty() ? findPort(app, 6000) : Integer.parseInt(typed[1]);
                if (at <= 0) {
                    post(app, t("페어링 창을 찾지 못했습니다", "Could not find the pairing window"), t("창이 열려 있으면 코드 뒤에 한 칸 띄고 포트도 넣으세요. 포트는 창의 'IP 주소 및 포트'에서 : 뒤의 숫자입니다. 예: 123456 37123", "If the window is open, enter the port as well, after the code and a space. The port is the number after : in 'IP address & Port'. Example: 123456 37123"), true);
                    return;
                }
                Starter.pair(app, at, typed[0]);
                if (Starter.paired) {
                    waiting = false;
                    app.stopService(new Intent(app, PairNotice.class));
                    SystemClock.sleep(300);  // its end takes the notification along
                    post(app, t("등록했습니다", "Registered"), Link.alive() ? t("이제 PC 없이 쓸 수 있습니다. 눌러서 앱으로 돌아가세요.", "You no longer need a PC. Tap to go back to the app.") : t("앱에서 '지금 연결'을 눌러 보세요.", "Try 'Connect now' in the app."), false);
                } else post(app, t("등록하지 못했습니다", "Could not register"), Starter.problem.isEmpty() ? t("다시 시도해 주세요.", "Please try again.") : Starter.problem, true);
            }).start();
        }
    }
}
