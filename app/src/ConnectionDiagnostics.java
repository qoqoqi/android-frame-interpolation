package local.fg.control;

import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Bundle;
import android.os.PowerManager;
import android.provider.Settings;
import android.view.Display;

import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;
import java.util.TreeSet;

/** Observed connection events and the report the user chooses to share. Does not start or stop the broker. */
final class ConnectionDiagnostics {
    private ConnectionDiagnostics() {}

    static void recordDrop(Context c, long lived, String why) {
        final long at = System.currentTimeMillis();
        Link.prefs.edit().putLong("droppedAt", at).putLong("droppedAfter", lived)
                .putString("droppedWhy", why).putString("droppedTransport", transport(c)).apply();
    }

    static void recoveryFailed(Context c, String phase) {
        final long at = System.currentTimeMillis();
        Link.prefs.edit().putLong("recoveryFailedAt", at).putString("recoveryFailedPhase", phase)
                .putString("recoveryFailedTransport", transport(c)).apply();
    }

    /** Snapshot only the transport/USB flags at the event; never retain the network name, address, or exception message. */
    private static String transport(Context c) {
        String w = "모름", a = "모름", d = "모름", u = "USB 상태 모름";
        try { w = Starter.wifi(c) ? "연결됨" : "없음"; } catch (RuntimeException ignored) { }
        try { a = Integer.toString(Starter.setting(c, Settings.Global.ADB_ENABLED)); } catch (RuntimeException ignored) { }
        try { d = Integer.toString(Starter.setting(c, Starter.WIRELESS)); } catch (RuntimeException ignored) { }
        try { u = usb(c); } catch (RuntimeException ignored) { }
        return "와이파이: " + w + ", USB 디버깅: " + a + ", 무선 디버깅: " + d + ", " + u;
    }

    /** The adb daemon restarts, and the broker ends with it, when the USB mode changes: worth knowing after a drop. */
    static String usb(Context c) {
        final Intent i = c.registerReceiver(null, new IntentFilter("android.hardware.usb.action.USB_STATE"));
        if (i == null) return "USB 상태 모름";
        final StringBuilder b = new StringBuilder(i.getBooleanExtra("connected", false) ? "USB 연결됨" : "USB 안 꽂힘");
        for (String f : new String[]{"adb", "mtp", "ptp", "rndis", "midi", "accessory", "ncm"}) if (i.getBooleanExtra(f, false)) b.append(' ').append(f);
        return b.toString();
    }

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
                + "\n연결: " + (s != null ? "됨" : "안 됨") + ", 등록: " + (Starter.enrolled() ? "함" : "안 함") + ", 제조사 루트 서비스: " + (!Root.there() ? "없음" : Vendor.failed ? "실패" : Vendor.known() ? "사용" : "있음") + ", 설정 변경 권한: " + (Starter.allowed(c) ? "있음" : "없음")
                + "\nUSB 디버깅: " + Starter.setting(c, Settings.Global.ADB_ENABLED) + ", 무선 디버깅: " + Starter.setting(c, Starter.WIRELESS) + ", 와이파이: " + (Starter.wifi(c) ? "연결됨" : "없음")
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
                + (Starter.problem.isEmpty() ? "" : "\n문제: " + Starter.problem)
                + (s == null || s.getString("message", "").isEmpty() ? "" : "\n보간: " + s.getString("message"))
                + (s == null || s.getString("stat", "").isEmpty() ? "" : "\n" + s.getString("stat"))
                + (s == null || s.getString("session", "").isEmpty() ? "" : "\n" + s.getString("session"))
                + "\n열쇠: " + (Starter.enrolled() ? Adb.tryKey(c) : "-")
                + DiagnosticText.LAST + (log.isEmpty() ? "" : "[연결 프로그램]\n" + log + (log.endsWith("\n") ? "" : "\n")) + "[연결 시도]\n" + Link.prefs.getString("trace", "없음");
    }

    private static String expiry(Context c) {
        if (!Starter.enrolled()) return "-";
        final long until = Starter.expires(c);
        return until == 0 ? "없음" : until < 0 ? "모름" : Policy.daysLeft(until, System.currentTimeMillis()) + "일 남음";
    }

    /** When the connection was last lost, and how long it had held. */
    static String dropped() {
        final long at = Link.prefs.getLong("droppedAt", 0), lived = Link.prefs.getLong("droppedAfter", 0);
        if (at == 0) return "없음";
        return DiagnosticText.dropped(at, lived, Link.prefs.getString("droppedWhy", ""));
    }

    private static String lastRecoveryFailure() {
        final long at = Link.prefs.getLong("recoveryFailedAt", 0);
        return at == 0 ? "없음" : DiagnosticText.recoveryFailure(at, Link.prefs.getString("recoveryFailedPhase", "단계 모름"));
    }

    private static String eventTransport(String key) {
        return DiagnosticText.eventTransport(Link.prefs.getString(key, ""));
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
