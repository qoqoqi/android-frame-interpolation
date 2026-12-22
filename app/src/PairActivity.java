package local.fg.control;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.InputFilter;
import android.text.InputType;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.net.InetAddress;
import java.net.NetworkInterface;
import java.util.Collections;

/**
 * Registration without a PC, by wireless debugging's "pair device with pairing code". Not exported: no other app can
 * open this screen or hand it a code, and the code is read only from the field below, never from an intent or a
 * notification. The system's pairing dialog has to stay open while the code is typed here, so the settings open next
 * to this screen when the device can split it.
 */
public class PairActivity extends Activity {
    private final Handler main = new Handler(Looper.getMainLooper());
    private TextView state, found;
    private EditText code, port;
    private Button go, off, notice;
    private NsdManager nsd;
    private NsdManager.DiscoveryListener listening;
    private volatile int heard;  // the pairing port announced by this device, 0 while none
    private boolean tried;  // a problem from before this screen is not about pairing

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        Ui.window(this);
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setFitsSystemWindows(true);
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        final int p = Ui.dp(scroll, 20);
        col.setPadding(p, p, p, p);
        scroll.addView(col);
        setContentView(scroll);

        TextView name = Ui.text(this, "PC 없이 등록", 24, Ui.TEXT);
        name.setTypeface(Typeface.DEFAULT_BOLD);
        col.addView(name);

        LinearLayout how = Ui.card(this, col);
        how.addView(Ui.title(this, "순서"));
        TextView steps = Ui.text(this, "1. 개발자 옵션에서 USB 디버깅을 켭니다. 꺼져 있으면 연결이 유지되지 않습니다.\n"
                + "2. 와이파이에 연결하고 무선 디버깅을 켭니다. 묻는 창에서 '이 네트워크에서 항상 허용'을 선택하세요.\n"
                + "3. 아래 '알림으로 코드 입력'을 누릅니다.\n"
                + "4. 무선 디버깅 화면에서 '페어링 코드로 기기 페어링'을 눌러 창을 띄웁니다. 그 창은 코드를 넣을 때까지 화면에 있어야 하므로, 이 앱으로 돌아오지 말고 알림 패널을 내려 알림의 '코드 입력' 칸에 창에 보이는 6자리 코드를 넣으세요.\n"
                + "분할 화면이나 팝업 창으로 이 화면과 함께 띄울 수 있는 기기에서는 아래 입력칸에 넣어도 됩니다.", 14, Ui.TEXT);
        how.addView(steps);
        Ui.gap(steps, 6);
        Button open = button(how, "개발자 옵션 열기");
        Ui.gap(open, 10);
        open.setOnClickListener(v -> {
            // next to this screen when it is split; a full-screen switch otherwise
            final Intent i = new Intent(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS).addFlags(Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT | Intent.FLAG_ACTIVITY_NEW_TASK);
            try {
                startActivity(i);
            } catch (ActivityNotFoundException e) {
                Toast.makeText(this, "개발자 옵션을 열지 못했습니다. 설정에서 직접 여세요.", Toast.LENGTH_LONG).show();
            }
        });

        LinearLayout enter = Ui.card(this, col);
        enter.addView(Ui.title(this, "페어링 코드"));
        found = Ui.text(this, "", 14, Ui.DIM);
        enter.addView(found);
        notice = button(enter, "알림으로 코드 입력 (권장)");
        Ui.gap(notice, 10);
        notice.setOnClickListener(v -> askByNotice());
        code = field(enter, "6자리 코드", 6);
        port = field(enter, "포트 (찾지 못할 때만: 창의 'IP 주소 및 포트'에서 : 뒤 숫자)", 5);
        go = button(enter, "등록");
        Ui.gap(go, 10);
        go.setOnClickListener(v -> start());
        state = Ui.text(this, "", 14, Ui.TEXT);
        enter.addView(state);
        Ui.gap(state, 8);

        LinearLayout after = Ui.card(this, col);
        after.addView(Ui.title(this, "등록한 뒤"));
        TextView afterText = Ui.text(this, "등록이 끝나면 무선 디버깅은 꺼도 됩니다. 보간 프로그램은 USB 디버깅으로 계속 돌고, 기기를 다시 켠 뒤에는 앱이 무선 디버깅을 잠깐 켰다가 끕니다."
                + " 켜 둔 동안에는 같은 와이파이의 기기가 접속을 시도할 수 있는 포트가 열려 있습니다(페어링된 기기만 들어올 수 있습니다).", 14, Ui.TEXT);
        after.addView(afterText);
        Ui.gap(afterText, 6);
        off = button(after, "무선 디버깅 끄기");
        Ui.gap(off, 10);
        off.setOnClickListener(v -> new Thread(() -> Starter.wirelessOff(getApplicationContext())).start());
        TextView undo = Ui.text(this, "이상하면 앱의 '권한과 등록'에서 '자동 연결 등록 해제'를 누르세요. 권한을 돌려주고 자동 연결을 끕니다. 열쇠는 남겨 두어 다시 등록해도 '페어링된 기기' 목록이 늘지 않으며, 열쇠까지 지우려면 이어서 '신뢰 지우기'를 누르세요.", 13, Ui.DIM);
        after.addView(undo);
        Ui.gap(undo, 8);
    }

    private EditText field(LinearLayout into, String hint, int max) {
        EditText e = new EditText(this);
        e.setHint(hint);
        e.setHintTextColor(Ui.DIM);
        e.setTextColor(Ui.TEXT);
        e.setTextSize(18);
        e.setInputType(InputType.TYPE_CLASS_NUMBER);
        e.setFilters(new InputFilter[]{new InputFilter.LengthFilter(max)});
        e.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        e.setBackgroundTintList(Ui.tint());
        into.addView(e, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return e;
    }

    private Button button(LinearLayout into, String s) {
        Button b = new Button(this);
        b.setText(s);
        b.setAllCaps(false);
        b.setTextColor(Ui.TEXT);
        b.setTextSize(16);
        b.setMinHeight(Ui.dp(into, 48));
        b.setBackgroundTintList(ColorStateList.valueOf(0xFF2B3B38));
        into.addView(b);
        return b;
    }

    private void start() {
        final String c = code.getText().toString().trim();
        if (!c.matches("[0-9]{6}")) {
            Toast.makeText(this, "창에 보이는 6자리 숫자를 넣으세요.", Toast.LENGTH_LONG).show();
            return;
        }
        final String typed = port.getText().toString().trim();
        final int p = typed.isEmpty() ? heard : Integer.parseInt(typed);
        if (p <= 0 || p > 65535) {
            Toast.makeText(this, "페어링 창을 아직 찾지 못했습니다. 창이 열려 있는지 보거나, 창에 보이는 포트를 넣으세요.", Toast.LENGTH_LONG).show();
            return;
        }
        code.setText("");  // used once; a new dialog shows a new code
        tried = true;
        go.setEnabled(false);
        new Thread(() -> Starter.pair(getApplicationContext(), p, c)).start();
    }

    /** The code is typed in a notification, so the system's pairing dialog can stay on screen while it is. */
    private void askByNotice() {
        if (!PairNotice.allowed(this)) {
            requestPermissions(new String[]{android.Manifest.permission.POST_NOTIFICATIONS}, 1);
            return;
        }
        PairNotice.ask(this);
        Toast.makeText(this, "이제 설정에서 페어링 코드 창을 연 뒤, 알림 패널을 내려 코드를 넣으세요.", Toast.LENGTH_LONG).show();
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        if (request != 1) return;
        if (results.length > 0 && results[0] == android.content.pm.PackageManager.PERMISSION_GRANTED) askByNotice();
        else Toast.makeText(this, "알림을 허용하지 않으면 알림으로 코드를 넣을 수 없습니다. 아래 입력칸을 쓰세요.", Toast.LENGTH_LONG).show();
    }

    @Override
    protected void onResume() {
        super.onResume();
        listen();
        poll.run();
    }

    @Override
    protected void onPause() {
        super.onPause();
        main.removeCallbacks(poll);
        // In a split screen this side may pause while the user types in the other one: keep listening then.
        if (!isInMultiWindowMode()) quiet();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        quiet();
    }

    private final Runnable poll = new Runnable() {
        @Override
        public void run() {
            refresh();
            main.postDelayed(this, 500);
        }
    };

    private void refresh() {
        found.setText(heard > 0 ? "열려 있는 페어링 창을 찾았습니다." : "열려 있는 페어링 창을 찾는 중입니다.");
        go.setEnabled(!Starter.busy);
        off.setVisibility(Starter.paired && Settings.Global.getInt(getContentResolver(), "adb_wifi_enabled", 0) == 1 ? View.VISIBLE : View.GONE);
        if (Starter.busy) say(Starter.step.isEmpty() ? "등록하는 중입니다." : Starter.step, Ui.TEXT);
        else if (tried && !Starter.problem.isEmpty()) say(Starter.problem, Ui.WARN);
        else if (Starter.enrolled()) say(Link.alive() ? "등록했습니다. 보간 프로그램이 돌고 있습니다." : "등록되어 있습니다.", Ui.ACCENT);
        else say("", Ui.TEXT);
    }

    private void say(String s, int color) {
        state.setText(s);
        state.setTextColor(color);
    }

    /**
     * Listens for the pairing service this device announces while its dialog is open. Only an announcement whose
     * address is one of this device's own counts: another device on the Wi-Fi may announce one too. Even a false one
     * would learn nothing, since the code itself never crosses the connection.
     */
    private void listen() {
        if (listening != null) return;
        nsd = getSystemService(NsdManager.class);
        listening = new NsdManager.DiscoveryListener() {
            @Override public void onServiceFound(NsdServiceInfo i) {
                nsd.resolveService(i, new NsdManager.ResolveListener() {
                    @Override public void onResolveFailed(NsdServiceInfo x, int e) { }
                    @Override public void onServiceResolved(NsdServiceInfo x) {
                        if (own(x.getHost())) heard = x.getPort();
                    }
                });
            }
            @Override public void onServiceLost(NsdServiceInfo i) { heard = 0; }
            @Override public void onDiscoveryStarted(String t) { }
            @Override public void onDiscoveryStopped(String t) { }
            @Override public void onStartDiscoveryFailed(String t, int e) { }
            @Override public void onStopDiscoveryFailed(String t, int e) { }
        };
        try {
            nsd.discoverServices("_adb-tls-pairing._tcp", NsdManager.PROTOCOL_DNS_SD, listening);
        } catch (RuntimeException e) {
            listening = null;
        }
    }

    private void quiet() {
        if (listening == null) return;
        try {
            nsd.stopServiceDiscovery(listening);
        } catch (RuntimeException ignored) {  // it never started
        }
        listening = null;
    }

    static boolean own(InetAddress a) {
        if (a == null) return false;
        try {
            for (NetworkInterface n : Collections.list(NetworkInterface.getNetworkInterfaces()))
                for (InetAddress x : Collections.list(n.getInetAddresses())) if (x.equals(a)) return true;
        } catch (Exception ignored) {
        }
        return false;
    }
}
