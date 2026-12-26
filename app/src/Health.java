package local.fg.control;

import static local.fg.control.Lang.t;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.PowerManager;
import android.provider.Settings;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.List;

/**
 * What the connection rests on, one line each: how it stands, and the settings page that changes it. The registration,
 * the first page and the connection page all show these, so that the same thing is always said the same way. Nothing
 * here changes a setting; the buttons only open the system's own page.
 */
final class Health {
    enum Need {DEVELOPER, USB, WIFI, NOTICE, REGISTERED, KEY, BATTERY}

    static final class Item {
        final Need need;
        final String name, about, button;
        final boolean ok;

        Item(Need need, boolean ok, String name, String about, String button) {
            this.need = need;
            this.ok = ok;
            this.name = name;
            this.about = about;
            this.button = button;
        }
    }

    static Item of(Context c, Need n) {
        return of(c, n, false); // registration always requires Wi-Fi, even if a broker is already running
    }

    static Item of(Context c, Need n, boolean live) {
        switch (n) {
            case DEVELOPER: {
                final boolean on = Starter.setting(c, Settings.Global.DEVELOPMENT_SETTINGS_ENABLED) == 1 || Starter.setting(c, Settings.Global.ADB_ENABLED) == 1;
                return new Item(n, on, t("개발자 옵션", "Developer options"), on ? t("켜져 있습니다.", "On.") : t("휴대전화 정보에서 '빌드 번호'를 7번 누르세요.", "Press 'Build number' 7 times under About phone."), t("휴대전화 정보 열기", "Open About phone"));
            }
            case USB: {
                final boolean on = Starter.setting(c, Settings.Global.ADB_ENABLED) == 1;
                return new Item(n, on, t("USB 디버깅", "USB debugging"), on ? t("켜져 있습니다. 끄면 연결이 끊깁니다.", "On. Turning it off ends the connection.") : t("개발자 옵션에서 켜세요. 꺼져 있으면 연결이 유지되지 않습니다.", "Turn it on in the developer options. The connection does not last while it is off."), t("개발자 옵션 열기", "Open developer options"));
            }
            case WIFI: {
                final boolean on = Starter.wifi(c);
                return new Item(n, on || live, t("와이파이", "Wi-Fi"), on ? t("연결되어 있습니다.", "Connected.") : live ? t("연결 유지에는 필요하지 않습니다. 다시 연결할 때 필요합니다.", "Not needed to stay connected. Needed to connect again.")
                        : t("연결을 시작할 때 필요합니다. 와이파이가 없으면 USB로 PC의 설치 도구를 이용하세요.", "Needed to start the connection. Without Wi-Fi, use the installer on a PC over USB."), t("와이파이 설정 열기", "Open Wi-Fi settings"));
            }
            case NOTICE: {
                final boolean on = PairNotice.allowed(c);
                return new Item(n, on, t("알림", "Notifications"), on ? t("허용되어 있습니다.", "Allowed.") : Vendor.usable() ? t("연결이 끊기면 알려 주는 데 씁니다.", "Used to tell you when the connection is lost.") : t("페어링 코드를 알림에 넣고, 연결이 끊기면 알려 주는 데 씁니다.", "Used to enter the pairing code and to tell you when the connection is lost."), t("알림 허용", "Allow notifications"));
            }
            case REGISTERED: {
                final boolean on = Starter.enrolled() && !Starter.forgotten() && Starter.allowed(c);
                return new Item(n, on, t("이 기기에 등록", "Registered on this device"), on ? Link.auto() ? t("끊겨도 와이파이에서 스스로 다시 연결합니다.", "Connects again by itself over Wi-Fi.") : t("등록되어 있습니다. 자동 연결은 꺼져 있습니다.", "Registered. Automatic connection is off.") : Starter.enrolled() ? t("등록이 풀렸거나 권한이 온전하지 않습니다. 다시 등록하세요.", "The registration is gone or a permission is missing. Register again.")
                        : t("등록하지 않으면 끊겼을 때 스스로 돌아오지 못합니다.", "Not yet. Without it, a lost connection does not come back by itself."), Starter.enrolled() ? t("다시 등록", "Register again") : t("등록하기", "Register"));
            }
            case KEY: {
                final long until = Starter.expires(c);
                final int left = until <= 0 ? 0 : Policy.daysLeft(until, System.currentTimeMillis());
                return new Item(n, until == 0, t("등록 유효 기간", "Registration lifetime"), until == 0 ? t("기간 제한이 없습니다.", "No time limit.")
                        : (until < 0 ? t("안드로이드는 등록한 지 7일이 지나면 등록을 지웁니다.", "Android removes a registration after 7 days.") : left > 0 ? left + t("일 뒤 안드로이드가 등록을 지웁니다.", " day(s) left until Android removes the registration.") : t("기간이 지났습니다. 다음에 끊기면 다시 등록해야 합니다.", "The time is up. You will have to register again after the next disconnection."))
                        + t(" 계속 쓰려면 개발자 옵션에서 'adb 승인 시간 제한 사용 중지'를 켜세요. 이 기기에 허용한 PC의 승인도 함께 유지됩니다.", " To keep it, turn on 'Disable adb authorization timeout' in the developer options. This also keeps the approval of PCs you allowed on this device."), t("개발자 옵션 열기", "Open developer options"));
            }
            default: {
                final boolean on = c.getSystemService(PowerManager.class).isIgnoringBatteryOptimizations(Broker.PKG);
                return new Item(n, on, t("배터리 제한", "Battery restriction"), on ? t("제한이 없습니다.", "None.") : t("제한이 있으면 기기를 켠 뒤 다시 연결하는 일이 늦어질 수 있습니다.", "With a restriction, connecting again after a restart may take longer."), t("제한 풀기", "Remove it"));
            }
        }
    }

    static List<Item> all(Context c, Need... needs) {
        final List<Item> l = new ArrayList<>();
        for (Need n : needs) l.add(of(c, n));
        return l;
    }

    /** Opens where this is changed. */
    static void fix(Activity a, Need n) {
        switch (n) {
            case DEVELOPER:
                open(a, page(Settings.ACTION_DEVICE_INFO_SETTINGS, "build_number"), t("설정에서 휴대전화 정보를 직접 여세요.", "Open About phone in the settings yourself."));
                break;
            case USB:
                developer(a, "enable_adb");
                break;
            case KEY:
                developer(a, "adb_authorization_timeout");
                break;
            case WIFI:
                try {
                    a.startActivity(Recovery.wifiPanel(a));
                } catch (RuntimeException e) {
                    open(a, new Intent(Settings.ACTION_WIFI_SETTINGS), t("설정에서 와이파이를 직접 여세요.", "Open Wi-Fi in the settings yourself."));
                }
                break;
            case NOTICE:
                // the system asks at most twice; after that only its own page helps
                if (android.os.Build.VERSION.SDK_INT >= 33 && a.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != android.content.pm.PackageManager.PERMISSION_GRANTED
                        && (!Link.prefs.getBoolean("askedNotice", false) || a.shouldShowRequestPermissionRationale(Manifest.permission.POST_NOTIFICATIONS))) {
                    Link.prefs.edit().putBoolean("askedNotice", true).apply();
                    a.requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1);
                } else open(a, new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, Broker.PKG), t("설정에서 이 앱의 알림을 허용하세요.", "Allow notifications for this app in the settings."));
                break;
            case REGISTERED:
                a.startActivity(new Intent(a, PairActivity.class));
                break;
            default:
                open(a, new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:" + Broker.PKG)), t("설정에서 이 앱의 배터리 사용을 '제한 없음'으로 바꾸세요.", "Set the battery use of this app to 'Unrestricted' in the settings."));
        }
    }

    /** The developer options, scrolled to one line where the system's settings support that. */
    static void developer(Activity a, String key) {
        open(a, page(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS, key), t("설정에서 개발자 옵션을 직접 여세요.", "Open the developer options in the settings yourself."));
    }

    private static Intent page(String action, String key) {
        final Bundle b = new Bundle();
        b.putString(":settings:fragment_args_key", key);
        return new Intent(action).putExtra(":settings:fragment_args_key", key).putExtra(":settings:show_fragment_args", b);
    }

    private static void open(Activity a, Intent i, String otherwise) {
        try {
            a.startActivity(i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK));  // cleared: a settings window that is open already would come up as it was left, on some other page
        } catch (RuntimeException e) {  // no such page, or not for apps
            Toast.makeText(a, otherwise, Toast.LENGTH_LONG).show();
        }
    }

    private Health() {
    }
}
