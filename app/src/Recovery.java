package local.fg.control;

import static local.fg.control.Lang.t;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.provider.Settings;
import android.widget.TextView;

/** Private entry for a user-tapped recovery notification. Recheck; the posted action may be stale. */
public final class Recovery extends Activity {
    static RecoveryStep step(Context c) {
        if (Link.alive()) return RecoveryStep.LIVE;
        if (Starter.busy || Starter.enrolling) return RecoveryStep.BUSY;
        if (Vendor.usable()) return RecoveryStep.RETRY;  // needs nothing of the below
        return RecoveryStep.choose(false, false, Starter.enrolled() && !Starter.forgotten() && Starter.allowed(c),
                Starter.setting(c, Settings.Global.ADB_ENABLED) == 1, Starter.wifi(c));
    }

    static Intent wifiPanel(Context c) {
        Intent i = new Intent(Settings.Panel.ACTION_WIFI);
        return i.resolveActivity(c.getPackageManager()) != null ? i : new Intent(Settings.ACTION_WIFI_SETTINGS);
    }

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (saved != null) { finish(); return; } // do not replay a tap on recreation
        switch (step(this)) {
            case RETRY:
                final TextView status = new TextView(this);
                status.setText(t("연결하는 중…", "Connecting…"));
                status.setGravity(android.view.Gravity.CENTER);
                setContentView(status);
                Link.again();
                new Thread(() -> {
                    final boolean ok = Starter.start(getApplicationContext());
                    runOnUiThread(() -> {
                        if (isFinishing() || isDestroyed()) return;
                        if (!ok) startActivity(new Intent(this, MainActivity.class));
                        finish();
                    });
                }).start();
                return;
            case WIFI: Health.fix(this, Health.Need.WIFI); break;
            case USB: Health.fix(this, Health.Need.USB); break;
            case REGISTER:
                // Into the app's own task. This activity's task is kept out of the recent apps, and stays so after finish(), but
                // registering means going to the settings and coming back. One that is open already is brought forward as it is.
                startActivity(new Intent(this, PairActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP));
                break;
            default: break; // already connected or recovering
        }
        finish();
    }
}
