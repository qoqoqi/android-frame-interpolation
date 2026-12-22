package local.fg.control;

import android.Manifest;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.RemoteInput;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.drawable.Icon;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.os.Build;
import android.os.Bundle;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Takes the pairing code from a notification. The system's pairing dialog has to stay on screen while the code is
 * typed, and it goes away when another app comes to the front: so the code is typed in the notification shade, which
 * leaves the dialog where it is. The receiver is not exported and only reads the code from the notification's own
 * input field. The pairing port is looked up when the code arrives, since this app is not in the front then.
 */
final class PairNotice {
    private static final String CHANNEL = "pair", KEY = "code";
    private static final int ID = 36;

    private PairNotice() {
    }

    static boolean allowed(Context c) {
        return Build.VERSION.SDK_INT < 33 || c.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED;
    }

    /** The notification with the field the code is typed in. */
    static void ask(Context c) {
        post(c, "페어링 코드를 입력하세요", "설정의 '페어링 코드로 기기 페어링' 창을 연 채로, 창에 보이는 6자리 코드를 아래 칸에 넣으세요.", true);
    }

    private static void post(Context c, String title, String text, boolean input) {
        final NotificationManager nm = c.getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, "PC 없이 등록", NotificationManager.IMPORTANCE_HIGH));
        int icon = c.getResources().getIdentifier("tile", "drawable", c.getPackageName());
        final Notification.Builder b = new Notification.Builder(c, CHANNEL)
                .setSmallIcon(Icon.createWithResource(c, icon != 0 ? icon : android.R.drawable.ic_dialog_info))
                .setContentTitle(title)
                .setContentText(text)
                .setStyle(new Notification.BigTextStyle().bigText(text))
                .setOnlyAlertOnce(true)
                .setOngoing(input)
                .setAutoCancel(!input)
                .setCategory(Notification.CATEGORY_STATUS);
        if (input) {
            // mutable, so the system can put the typed text in; the intent names this app's own receiver
            final PendingIntent pi = PendingIntent.getBroadcast(c, 0, new Intent(c, Reply.class), PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
            b.addAction(new Notification.Action.Builder(Icon.createWithResource(c, android.R.drawable.ic_menu_send), "코드 입력", pi)
                    .addRemoteInput(new RemoteInput.Builder(KEY).setLabel("6자리 코드").build()).build());
        }
        nm.notify(ID, b.build());
    }

    static void cancel(Context c) {
        c.getSystemService(NotificationManager.class).cancel(ID);
    }

    /** The port of this device's own open pairing dialog, 0 when none is announced within the time. */
    static int findPort(Context c, long millis) {
        final NsdManager nsd = c.getSystemService(NsdManager.class);
        final int[] got = {0};
        final CountDownLatch found = new CountDownLatch(1);
        final NsdManager.DiscoveryListener l = new NsdManager.DiscoveryListener() {
            @Override public void onServiceFound(NsdServiceInfo i) {
                nsd.resolveService(i, new NsdManager.ResolveListener() {
                    @Override public void onResolveFailed(NsdServiceInfo x, int e) { }
                    @Override public void onServiceResolved(NsdServiceInfo x) {
                        if (PairActivity.own(x.getHost())) {
                            got[0] = x.getPort();
                            found.countDown();
                        }
                    }
                });
            }
            @Override public void onServiceLost(NsdServiceInfo i) { }
            @Override public void onDiscoveryStarted(String t) { }
            @Override public void onDiscoveryStopped(String t) { }
            @Override public void onStartDiscoveryFailed(String t, int e) { }
            @Override public void onStopDiscoveryFailed(String t, int e) { }
        };
        try {
            nsd.discoverServices("_adb-tls-pairing._tcp", NsdManager.PROTOCOL_DNS_SD, l);
        } catch (RuntimeException e) {
            return 0;
        }
        try {
            found.await(millis, TimeUnit.MILLISECONDS);
        } catch (InterruptedException ignored) {
        }
        try {
            nsd.stopServiceDiscovery(l);
        } catch (RuntimeException ignored) {  // it never started
        }
        return got[0];
    }

    /** The code typed into the notification. Not exported: only this app's own notification can reach it. */
    public static class Reply extends BroadcastReceiver {
        @Override
        public void onReceive(Context c, Intent i) {
            final Context app = c.getApplicationContext();
            final Bundle r = RemoteInput.getResultsFromIntent(i);
            final CharSequence typed = r == null ? null : r.getCharSequence(KEY);
            final String code = typed == null ? "" : typed.toString().trim();
            if (!code.matches("[0-9]{6}")) {
                post(app, "코드를 다시 넣으세요", "창에 보이는 6자리 숫자만 넣을 수 있습니다.", true);
                return;
            }
            post(app, "등록하는 중입니다", "페어링 창을 닫지 마세요.", false);
            // Not tied to this broadcast, which must end within seconds; the pairing runs as it does from the screen.
            new Thread(() -> {
                final int port = findPort(app, 5000);
                if (port <= 0) {
                    post(app, "페어링 창을 찾지 못했습니다", "설정의 '페어링 코드로 기기 페어링' 창이 열려 있는지 보고, 창에 보이는 새 코드를 넣으세요.", true);
                    return;
                }
                Starter.pair(app, port, code);
                if (Starter.paired) post(app, "등록했습니다", Link.alive() ? "보간 프로그램이 돌고 있습니다. 무선 디버깅은 꺼도 됩니다." : "등록되었습니다. 앱에서 '지금 연결'을 눌러 보세요.", false);
                else post(app, "등록하지 못했습니다", Starter.problem.isEmpty() ? "다시 시도해 주세요." : Starter.problem, true);
            }).start();
        }
    }
}
