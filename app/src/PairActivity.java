package local.fg.control;

import static local.fg.control.Lang.t;

import android.app.Activity;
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

/**
 * Registration without a PC, by wireless debugging's "pair device with pairing code". Not exported: no other app can
 * open this screen or hand it a code; the code is read only from the field below and from the field in this app's own
 * notification (PairNotice), never from an intent.
 *
 * Made for one screen: first everything that can be settled before, each line checking itself off, then a single trip to
 * the settings, from which nobody has to come back to finish.
 */
public class PairActivity extends Activity {
    private static final Health.Need[] FIRST = {Health.Need.DEVELOPER, Health.Need.USB, Health.Need.WIFI, Health.Need.NOTICE};

    private final Handler main = new Handler(Looper.getMainLooper());
    private final Ui.Row[] rows = new Ui.Row[FIRST.length];
    private LinearLayout before, after;
    private TextView state, found, last, doneTitle;
    private EditText code, port;
    private Button go, open, off;
    private Ui.Row key, battery;
    private PairFinder finder;
    private int heard;      // the port of this device's open pairing dialog, 0 while none
    private boolean tried;  // a problem from before this screen is not about pairing

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        Ui.window(this);
        tried = PairNotice.waiting;
        if (!PairNotice.waiting && !Starter.busy) Starter.paired = false;
        finder = new PairFinder(this, p -> heard = p);

        final boolean roomy = getResources().getConfiguration().screenWidthDp >= 560;
        final ScrollView scroll = new ScrollView(this);
        scroll.setDefaultFocusHighlightEnabled(false);
        scroll.setFillViewport(true);
        scroll.setFitsSystemWindows(true);
        final LinearLayout all = new LinearLayout(this);
        all.setGravity(android.view.Gravity.CENTER_HORIZONTAL);
        final LinearLayout col = Ui.column(this);
        final int p = Ui.dp(this, 20);
        col.setPadding(p, p, p, Ui.dp(this, 32));
        all.addView(col, new LinearLayout.LayoutParams(Math.min(getResources().getDisplayMetrics().widthPixels, Ui.dp(this, 680)), ViewGroup.LayoutParams.WRAP_CONTENT));
        scroll.addView(all);
        setContentView(scroll);

        Ui.heading(this, col, t("이 기기에서 등록하기", "Register on this device"));
        state = Ui.text(this, "", 15, Ui.WARN);
        state.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        col.addView(state);
        Ui.gap(state, 6);

        before = Ui.column(this);
        col.addView(before);
        Ui.note(this, before, t("아래 네 가지가 모두 체크되면 설정에 한 번 다녀오면 끝납니다.", "Once the four points below are ticked, one trip to the settings finishes it."), 4);
        for (int i = 0; i < FIRST.length; ++i) rows[i] = new Ui.Row(this, before, FIRST[i], String.valueOf(i + 1), roomy);

        Ui.section(this, before, t("5  설정에서 코드 넣기", "5  Enter the code in the settings"));
        last = Ui.text(this, t("① 아래 버튼을 누르면 개발자 옵션이 열립니다. 목록에서 '무선 디버깅' 글자를 눌러 들어가세요.\n", "① The button below opens the developer options. In the list, press the words 'Wireless debugging' to go in.\n")
                + t("② 무선 디버깅을 켭니다. 묻는 창이 뜨면 '이 네트워크에서 항상 허용'을 체크하고 허용하세요.\n", "② Turn wireless debugging on. If a window asks, tick 'Always allow on this network' and allow it.\n")
                + t("③ '페어링 코드로 기기 페어링'을 누르세요. 6자리 코드가 나옵니다.\n", "③ Press 'Pair device with pairing code'. A 6-digit code appears.\n")
                + t("④ 그 화면 그대로, 위에 뜨는 이 앱의 알림에서 '코드 입력'을 눌러 코드를 넣으세요. 알림이 안 보이면 화면 위쪽을 쓸어내리세요.", "④ Stay on that page, press 'Enter code' in this app's notification at the top and type the code. If you do not see the notification, swipe down from the top of the screen."), 15, Ui.TEXT);
        last.setLineSpacing(Ui.dp(this, 4), 1.1f);
        before.addView(last);
        Ui.gap(last, 6);
        Ui.note(this, before, t("이 앱으로 돌아오지 마세요. 설정 화면을 벗어나면 코드 창이 닫히고 코드도 바뀝니다.", "Do not come back to this app. When you leave the settings page, the code window closes and the code changes."), 10);
        open = Ui.button(this, before, t("설정 열고 코드 넣기", "Open settings and enter the code"), true);
        open.setOnClickListener(v -> begin());

        final LinearLayout by = Ui.fold(this, before, t("알림으로 안 될 때", "If the notification does not work"));
        found = Ui.note(this, by, "", 10);
        code = field(by, t("6자리 코드", "6-digit code"), 6);
        port = field(by, t("포트 (코드 창의 'IP 주소 및 포트'에서 : 뒤 숫자)", "Port (the number after : in 'IP address & Port' in the code window)"), 5);
        go = Ui.button(this, by, t("등록", "Register"), false);
        go.setOnClickListener(v -> start());

        after = Ui.panel(this, col);
        doneTitle = Ui.bold(this, "", 18, Ui.ACCENT);
        doneTitle.setAccessibilityHeading(true);
        after.addView(doneTitle);
        Ui.note(this, after, t("기기를 다시 켜거나 연결이 끊겨도 와이파이에서 앱이 스스로 연결합니다. 아래 두 가지를 해 두면 더 안정적입니다.", "After a restart or a lost connection, the app now connects by itself over Wi-Fi. The two points below make it more reliable."), 4);
        key = new Ui.Row(this, after, Health.Need.KEY, "!", roomy);
        battery = new Ui.Row(this, after, Health.Need.BATTERY, "!", roomy);
        off = Ui.button(this, after, t("무선 디버깅 끄기", "Turn wireless debugging off"), false);
        off.setOnClickListener(v -> new Thread(() -> Starter.wirelessOff(getApplicationContext())).start());
        Ui.button(this, after, t("완료", "Done"), true).setOnClickListener(v -> finish());
    }

    private EditText field(LinearLayout into, String hint, int max) {
        final EditText e = new EditText(this);
        e.setHint(hint);
        e.setHintTextColor(Ui.DIM);
        e.setTextColor(Ui.TEXT);
        e.setTextSize(18);
        e.setMinHeight(Ui.dp(this, 48));
        e.setInputType(InputType.TYPE_CLASS_NUMBER);
        e.setFilters(new InputFilter[]{new InputFilter.LengthFilter(max)});
        e.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        e.setBackgroundTintList(Ui.tint());
        into.addView(e, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return e;
    }

    /** The one trip to the settings. The code comes back through the notification. */
    private void begin() {
        for (Health.Need n : FIRST) {
            if (Health.of(this, n).ok) continue;
            Toast.makeText(this, t("먼저 할 일: ", "First: ") + Health.of(this, n).name, Toast.LENGTH_LONG).show();
            return;
        }
        tried = true;
        Starter.problem = "";
        PairNotice.begin(this);
        Health.developer(this, "toggle_adb_wireless");
    }

    private void start() {
        final String[] c = Policy.typed(code.getText().toString());
        if (c == null) {
            Toast.makeText(this, t("창에 보이는 6자리 숫자를 넣으세요.", "Enter the 6 digits shown in the window."), Toast.LENGTH_LONG).show();
            return;
        }
        final String typed = port.getText().toString().trim();
        final int p = typed.isEmpty() ? heard : Integer.parseInt(typed);
        if (p <= 0 || p > 65535) {
            Toast.makeText(this, t("페어링 창을 아직 찾지 못했습니다. 창이 열려 있는지 보거나, 창에 보이는 포트를 넣으세요.", "The pairing window has not been found yet. Check that it is open, or enter the port it shows."), Toast.LENGTH_LONG).show();
            return;
        }
        code.setText("");  // used once; a new dialog shows a new code
        tried = true;
        go.setEnabled(false);
        new Thread(() -> {
            Starter.pair(getApplicationContext(), p, c[0]);
            if (Starter.paired) PairNotice.end(getApplicationContext());
        }).start();
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        refresh();
    }

    @Override
    protected void onResume() {
        super.onResume();
        finder.start();
        poll.run();
    }

    @Override
    protected void onPause() {
        super.onPause();
        main.removeCallbacks(poll);
        // In a split screen this side may pause while the user types in the other one: keep listening then.
        if (!isInMultiWindowMode()) finder.stop();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        finder.stop();
        if (isFinishing() && PairNotice.waiting) PairNotice.end(this);
    }

    private final Runnable poll = new Runnable() {
        @Override
        public void run() {
            refresh();
            main.postDelayed(this, 500);
        }
    };

    private void refresh() {
        final boolean done = Starter.paired;
        Ui.show(before, !done);
        Ui.show(after, done);
        if (done) {
            Ui.say(doneTitle, Link.alive() ? t("등록했습니다. 연결되어 있습니다.", "Registered and connected.") : t("등록했습니다.", "Registered."));
            key.set(Health.of(this, Health.Need.KEY), "!");
            battery.set(Health.of(this, Health.Need.BATTERY), "!");
            Ui.show(off, Settings.Global.getInt(getContentResolver(), "adb_wifi_enabled", 0) == 1);
        } else {
            for (int i = 0; i < rows.length; ++i) rows[i].set(Health.of(this, FIRST[i]), String.valueOf(i + 1));
            Ui.say(found, t("분할 화면이나 팝업으로 설정과 이 화면을 함께 띄울 수 있을 때 쓰세요. ", "Use this if you can show the settings and this page together, in split screen or a pop-up. ") + (heard > 0 ? t("열려 있는 페어링 창을 찾았습니다.", "Found the open pairing window.") : t("열려 있는 페어링 창을 찾는 중입니다.", "Looking for an open pairing window.")));
            go.setEnabled(!Starter.busy);
            open.setEnabled(!Starter.busy);
        }
        final String s = Starter.busy ? Starter.step.isEmpty() ? t("등록하는 중입니다.", "Registering.") : Starter.step : tried && !Starter.problem.isEmpty() ? Starter.problem : "";
        Ui.say(state, s);
        state.setTextColor(Starter.busy ? Ui.TEXT : Ui.WARN);
        Ui.show(state, !s.isEmpty());
    }
}
