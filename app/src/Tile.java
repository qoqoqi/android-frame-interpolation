package local.fg.control;

import static local.fg.control.Lang.t;

import android.app.PendingIntent;
import android.content.Intent;
import android.os.Build;
import android.service.quicksettings.TileService;

public class Tile extends TileService {
    @Override
    public void onStartListening() {
        show();
    }

    @Override
    public void onClick() {
        final RecoveryStep step = Recovery.step(this);
        if (step == RecoveryStep.BUSY) return;
        if (step == RecoveryStep.RETRY) {  // registered: connect from here, without leaving the game
            if (Link.mode() == Broker.OFF) Link.mode(Link.lastMode());
            Link.again();
            new Thread(() -> {
                Starter.start(getApplicationContext());
                getMainExecutor().execute(this::show);
            }).start();
            show(true);
            return;
        }
        if (step != RecoveryStep.LIVE) {
            Intent i = new Intent(this, Recovery.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            if (Build.VERSION.SDK_INT >= 34) startActivityAndCollapse(PendingIntent.getActivity(this, 0, i, PendingIntent.FLAG_IMMUTABLE));
            else startActivityAndCollapse(i);
            return;
        }
        Link.mode(Link.mode() == Broker.OFF ? Link.lastMode() : Broker.OFF);
        show();
    }

    private void show() {
        show(Starter.busy);
    }

    private void show(boolean busy) {
        android.service.quicksettings.Tile t = getQsTile();
        if (t == null) return;
        final int m = Link.mode();
        final RecoveryStep step = Recovery.step(this);
        t.setState(step == RecoveryStep.LIVE && m != Broker.OFF ? android.service.quicksettings.Tile.STATE_ACTIVE : android.service.quicksettings.Tile.STATE_INACTIVE);
        t.setSubtitle(step != RecoveryStep.LIVE ? busy ? RecoveryStep.BUSY.label() : step.label() : m == Broker.OFF ? t("꺼짐", "Off") : m == Broker.ON ? t("항상", "Always") : t("선택한 게임", "Chosen games"));
        t.updateTile();
    }
}
