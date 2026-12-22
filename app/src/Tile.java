package local.fg.control;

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
        if (!Link.alive() && Starter.enrolled() && !Starter.forgotten()) {  // registered: connect from here, without leaving the game
            if (Link.mode() == Broker.OFF) Link.mode(Link.lastMode());
            Link.again();
            new Thread(() -> {
                Starter.start(getApplicationContext());
                getMainExecutor().execute(this::show);
            }).start();
            show(true);
            return;
        }
        if (!Link.alive()) {
            Intent i = new Intent(this, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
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
        t.setState(Link.alive() && m != Broker.OFF ? android.service.quicksettings.Tile.STATE_ACTIVE : android.service.quicksettings.Tile.STATE_INACTIVE);
        t.setSubtitle(!Link.alive() ? busy ? "연결하는 중" : "연결 필요" : m == Broker.OFF ? "꺼짐" : m == Broker.ON ? "항상" : "선택한 게임");
        t.updateTile();
    }
}
