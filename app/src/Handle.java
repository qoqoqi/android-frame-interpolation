package local.fg.control;

import static local.fg.control.Lang.t;

import android.content.Context;
import android.graphics.PixelFormat;
import android.hardware.display.DisplayManager;
import android.os.Binder;
import android.os.Handler;
import android.os.Looper;
import android.os.Parcel;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;

/**
 * The touch side of the frame rate window: an empty window of the app that a finger can drag. What one sees is drawn by
 * the interpolation itself (../../live/Live) at the same place, above its own picture. Split in two because an app's
 * window lies below that picture and would be captured with the game, and because newer Android versions only let real
 * apps open windows. It never takes the focus, so the buttons stay with the game.
 */
final class Handle extends Binder {
    static final int SHOW = FIRST_CALL_TRANSACTION, HIDE = SHOW + 1;

    private final Handler main = new Handler(Looper.getMainLooper());
    private final Context app;
    private View view;
    private WindowManager wm;
    private WindowManager.LayoutParams at;
    private int screenW, screenH;
    private float dp, holdX, holdY;

    Handle(Context app) {
        this.app = app;
    }

    @Override
    protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws android.os.RemoteException {
        if (code != SHOW && code != HIDE) return super.onTransact(code, data, reply, flags);
        if (Binder.getCallingUid() != 2000 && Binder.getCallingUid() != 0) throw new SecurityException();
        final int w = data.readInt(), h = data.readInt();
        final boolean small = data.dataAvail() >= 4 && data.readInt() == 1;
        main.post(() -> {
            hide();
            if (code == SHOW) show(w, h, small);
        });
        return true;
    }

    /** Any thread. */
    void gone() {
        main.post(this::hide);
    }

    private void hide() {
        if (view != null) wm.removeViewImmediate(view);
        view = null;
    }

    private void show(int w, int h, boolean small) {
        try {
            final Context c = app.createDisplayContext(app.getSystemService(DisplayManager.class).getDisplay(0)).createWindowContext(WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY, null);
            screenW = w;
            screenH = h;
            dp = c.getResources().getDisplayMetrics().density;
            wm = c.getSystemService(WindowManager.class);
            at = new WindowManager.LayoutParams(Math.round((small ? 52 : 116) * dp), Math.round((small ? 20 : 52) * dp), WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY, WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                    | WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS, PixelFormat.TRANSLUCENT);
            at.gravity = Gravity.TOP | Gravity.LEFT;
            at.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
            at.setFitInsetsTypes(0);
            at.setTitle("fg_handle");
            place(Link.prefs.getInt("hudX", w - at.width - Math.round(16 * dp)), Link.prefs.getInt("hudY", Math.round(16 * dp)));
            final View v = new View(c);
            v.setContentDescription(t("프레임 표시창", "Frame rate window"));
            v.setOnTouchListener(this::touch);
            wm.addView(v, at);
            view = v;
            tell();
        } catch (RuntimeException e) {  // no permission: do without it
            Log.w("fgcontrol", "frame rate window", e);
        }
    }

    private void place(int x, int y) {
        at.x = Math.max(0, Math.min(screenW - at.width, x));
        at.y = Math.max(0, Math.min(screenH - at.height, y));
    }

    private void tell() {
        Link.place(at.x + " " + at.y + " " + at.width + " " + at.height + " " + dp);
    }

    private boolean touch(View v, MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                holdX = e.getRawX() - at.x;
                holdY = e.getRawY() - at.y;
                break;
            case MotionEvent.ACTION_MOVE:
                place(Math.round(e.getRawX() - holdX), Math.round(e.getRawY() - holdY));
                wm.updateViewLayout(view, at);
                tell();
                break;
            case MotionEvent.ACTION_UP:
                Link.prefs.edit().putInt("hudX", at.x).putInt("hudY", at.y).apply();
                break;
        }
        return true;
    }
}
