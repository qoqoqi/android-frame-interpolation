package local.fg.control;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.util.Locale;

public class MainActivity extends Activity {
    private final Handler main = new Handler(Looper.getMainLooper());
    private TextView state, detail, how;
    private Button connect, pair;
    private LinearLayout col, help, fresh;
    private RadioGroup mode;
    private Button games, withdraw, trust;
    private volatile boolean keyed;  // the app still holds its adb key
    private Switch auto, stable, lowLatency;
    private TextView updNow, rights, rightsNow, autoAbout, freshTitle, freshHow;
    private Button check, update;
    private boolean filling;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        Starter.prepareFolder(this);
        Ui.window(this);
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setFitsSystemWindows(true);
        FrameLayout center = new FrameLayout(this);
        col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        final int p = Ui.dp(scroll, 20);
        col.setPadding(p, p, p, p);
        center.addView(col, new FrameLayout.LayoutParams(wide(), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER_HORIZONTAL));
        scroll.addView(center);
        setContentView(scroll);

        TextView name = Ui.text(this, "프레임 보간", 24, Ui.TEXT);
        name.setTypeface(Typeface.DEFAULT_BOLD);
        col.addView(name);

        LinearLayout now = Ui.card(this, col);
        state = Ui.text(this, "", 20, Ui.TEXT);
        state.setTypeface(Typeface.DEFAULT_BOLD);
        detail = Ui.text(this, "", 14, Ui.DIM);
        now.addView(state);
        now.addView(detail);
        Ui.gap(detail, 4);

        fresh = Ui.card(this, col);
        freshTitle = Ui.text(this, "", 17, Ui.ACCENT);
        freshTitle.setTypeface(Typeface.DEFAULT_BOLD);
        freshTitle.setAccessibilityHeading(true);
        fresh.addView(freshTitle);
        freshHow = Ui.text(this, "", 14, Ui.TEXT);
        fresh.addView(freshHow);
        Ui.gap(freshHow, 6);
        update = button(fresh, "");
        Ui.gap(update, 10);
        update.setOnClickListener(v -> {
            new Thread(() -> Update.install(getApplicationContext())).start();
            update.setEnabled(false);
        });
        Button page = button(fresh, "달라진 점 보기");
        page.setOnClickListener(v -> {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(Update.PAGE)));
            } catch (ActivityNotFoundException e) {
                Toast.makeText(this, "브라우저가 없습니다. PC에서 " + Update.PAGE + " 을 여세요.", Toast.LENGTH_LONG).show();
            }
        });

        help = Ui.card(this, col);
        help.addView(Ui.title(this, "연결하는 방법"));
        how = Ui.text(this, "", 14, Ui.TEXT);
        help.addView(how);
        Ui.gap(how, 6);
        pair = button(help, "PC 없이 등록");
        Ui.gap(pair, 10);
        pair.setOnClickListener(v -> startActivity(new Intent(this, PairActivity.class)));
        connect = button(help, "지금 연결");
        connect.setOnClickListener(v -> {
            Link.again();
            if (!Starter.busy) new Thread(() -> Starter.start(getApplicationContext())).start();
        });

        LinearLayout when = Ui.card(this, col);
        when.addView(Ui.title(this, "언제 켤까요"));
        mode = new RadioGroup(this);
        radio("끄기", Broker.OFF);
        radio("항상 켜기", Broker.ON);
        radio("선택한 게임에서만 켜기", Broker.GAMES);
        when.addView(mode);
        Ui.gap(mode, 4);
        games = button(when, "게임 고르기");
        games.setOnClickListener(v -> startActivity(new Intent(this, GamesActivity.class)));
        mode.setOnCheckedChangeListener((g, id) -> {
            if (filling) return;
            Link.mode(id - 100);
            refresh();
        });

        LinearLayout set = Ui.card(this, col);
        set.addView(Ui.title(this, "설정"));
        toggle(set, "프레임 표시창", "보간된 초당 프레임 수를 게임 위에 보여 줍니다. 끌어서 옮길 수 있습니다.", "fps", Link.fps());
        auto = toggle(set, "자동으로 연결", "", "auto", false);
        autoAbout = (TextView) set.getChildAt(set.getChildCount() - 1);
        toggle(set, "120Hz 유지", "시스템이 화면을 60Hz로 묶으면 60fps 게임은 보간되지 않습니다. 켜 두면 120Hz를 지키지만 더 뜨거울 수 있습니다.", "hold", Link.hold());
        TextView note = Ui.text(this, "보간이 켜져 있는 동안 화면 아래의 제스처 막대가 숨겨지고, 꺼지면 돌아옵니다.", 13, Ui.DIM);
        set.addView(note);
        Ui.gap(note, 10);

        LinearLayout upd = Ui.card(this, col);
        upd.addView(Ui.title(this, "업데이트"));
        updNow = Ui.text(this, "", 14, Ui.TEXT);
        upd.addView(updNow);
        Ui.gap(updNow, 4);
        check = button(upd, "업데이트 확인");
        Ui.gap(check, 10);
        check.setOnClickListener(v -> {
            Update.check(this, this::refresh);
            refresh();
        });
        TextView updAbout = Ui.text(this, "누를 때만 GitHub에서 최신 버전 번호를 확인합니다. 기기 정보나 사용 기록은 보내지 않습니다.", 13, Ui.DIM);
        upd.addView(updAbout);
        Ui.gap(updAbout, 6);

        LinearLayout moreCard = Ui.card(this, col);
        moreCard.addView(Ui.title(this, "고급"));
        TextView moreAbout = Ui.text(this, "처음에는 건드리지 않아도 됩니다. 화면이 걸리거나 조작이 늦게 느껴질 때 보세요.", 13, Ui.DIM);
        moreCard.addView(moreAbout);
        LinearLayout more = Ui.fold(this, moreCard, "화질과 지연 설정");
        toggle(more, "HUD 보호", "실험 기능입니다. 고정된 글자와 HUD의 찢어짐을 줄입니다. 가벼운 처리 중에는 적용되지 않습니다.", "hud", Link.hud());
        toggle(more, "가벼운 처리", "GPU 부담을 항상 줄입니다. 화질은 조금 떨어집니다. 꺼 두어도 프레임이 밀리면 자동으로 잠시 가볍게 처리합니다.", "light", Link.light());
        toggle(more, "간격 고르게", "게임 프레임이 들쭉날쭉 들어와도 일정한 박자로 보여 줍니다. 그럴 때만 지연이 최대 8 ms(120Hz 기준) 늘어납니다. 조작이 늦게 느껴지면 꺼 보세요.", "even", Link.even());
        stable = toggle(more, "안정 우선", "지연을 줄이려 하지 않고 여유 있는 값으로 고정합니다. 화면이 가끔 걸리면 켜 보세요.", "stable", Link.stable());
        lowLatency = toggle(more, "저지연 모드", "120Hz 화면의 60fps 게임에서 표시 대기 시간을 줄입니다. 60fps 입력이 일정해도 표시 대기열이 길어지면 보간 프레임을 일부 생략합니다.", "lowLatency", Link.lowLatency());
        toggle(more, "동작 표시", "왼쪽 위에 흰 네모를 보여 줍니다. 2개는 보간 중, 1개는 원본 그대로입니다.", "marks", Link.marks());
        toggle(more, "제스처 바 숨기기", "보간하는 동안 화면 아래 제스처 바를 숨겨 프레임이 늦게 나오지 않게 합니다. 게임을 마치고 홈으로 왔을 때 배경화면이 검게 나오면 꺼 보세요.", "bar", Link.bar());

        LinearLayout own = Ui.card(this, col);
        own.addView(Ui.title(this, "권한과 등록"));
        rightsNow = Ui.text(this, "", 14, Ui.TEXT);
        own.addView(rightsNow);
        Ui.gap(rightsNow, 4);
        LinearLayout ownMore = Ui.fold(this, own, "각 권한을 어디에 쓰는지");
        rights = Ui.text(this, "", 14, Ui.TEXT);
        ownMore.addView(rights);
        Ui.gap(rights, 6);
        withdraw = button(ownMore, "자동 연결 등록 해제");
        Ui.gap(withdraw, 10);
        withdraw.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle("자동 연결 등록을 해제할까요?")
                .setMessage("자동 연결을 끄고, 시스템 설정 변경과 다른 앱 위에 표시 권한을 돌려줍니다. 연결 프로그램이 지금 돌고 있지 않으면 다음에 연결될 때 돌려줍니다. 지금 연결은 끊지 않지만, 끊기거나 기기를 다시 켜면 'PC 없이 등록'이나 PC의 설치도구로 다시 연결해야 합니다. adb 열쇠는 이 앱에 남겨 두어, 다시 등록해도 무선 디버깅의 '페어링된 기기' 목록에 항목이 더 늘지 않습니다. 기기가 이 앱을 아예 믿지 않게 하려면 해제한 뒤 '신뢰 지우기'를 누르세요.")
                .setPositiveButton("해제", (d, w) -> new Thread(() -> {
                    Starter.withdraw(getApplicationContext());
                    keyed = Adb.hasKey();
                }).start())
                .setNegativeButton("취소", null).show());
        trust = button(ownMore, "신뢰 지우기");
        Ui.gap(trust, 10);
        trust.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle("이 앱의 열쇠를 지울까요?")
                .setMessage("앱이 가진 adb 열쇠를 지웁니다. 다시 등록하려면 새로 페어링해야 하고, 그때 '페어링된 기기' 목록에 fg-control이 새로 생깁니다. 지금 목록에 있는 fg-control 항목은 열쇠가 없으면 쓸모없으니, 이어서 열리는 개발자 옵션에서 무선 디버깅 > 페어링된 기기로 가서 지우세요.")
                .setPositiveButton("지우기", (d, w) -> new Thread(() -> {
                    Starter.forgetKey(getApplicationContext());
                    keyed = Adb.hasKey();
                    main.post(() -> {
                        try {
                            startActivity(new Intent(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS));
                        } catch (RuntimeException ignored) {  // no such screen: the user finds it in the settings
                        }
                    });
                }).start())
                .setNegativeButton("취소", null).show());

        LinearLayout tell = Ui.card(this, col);
        tell.addView(Ui.title(this, "문제 알리기"));
        TextView what = Ui.text(this, "기기, 화면, 앱 설정, 연결 상태와 최근 오류 기록을 복사합니다. 와이파이 이름이나 주소, 일련번호, 화면 내용, 게임 이름은 들어가지 않습니다. 'GitHub에 알리기'는 내용을 채운 이슈 화면을 브라우저로 엽니다. 직접 등록해야 올라가며 누구나 볼 수 있고, GitHub 로그인이 필요합니다.", 14, Ui.TEXT);
        tell.addView(what);
        Ui.gap(what, 6);
        Button issue = button(tell, "GitHub에 알리기");
        Ui.gap(issue, 10);
        issue.setOnClickListener(v -> tell(true));
        button(tell, "진단 정보 복사").setOnClickListener(v -> tell(false));
        wake(getIntent());
    }

    /** Copies the diagnostics and, for `issue`, opens the form for a new issue filled in with them. Nothing is sent from here. */
    private void tell(boolean issue) {
        new Thread(() -> {
            final String r = Starter.report(getApplicationContext());
            final Uri to = issue ? form(r) : null;
            main.post(() -> {
                getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("진단 정보", r));
                // It is for pasting once, not for keeping: clear it later if it is still ours.
                main.postDelayed(() -> {
                    final ClipboardManager cm = getSystemService(ClipboardManager.class);
                    final ClipData clip = cm.getPrimaryClip();
                    if (clip != null && clip.getItemCount() > 0 && r.equals(String.valueOf(clip.getItemAt(0).getText()))) cm.clearPrimaryClip();
                }, 10 * 60 * 1000);
                String said = issue ? "전체 기록을 복사해 두었습니다. 진단 정보 칸이 비었거나 앞부분이 빠졌으면 붙여 넣으세요." : "복사했습니다.";
                try {
                    if (issue) startActivity(new Intent(Intent.ACTION_VIEW, to));
                } catch (ActivityNotFoundException e) {
                    said = "브라우저가 없습니다. 진단 정보를 복사했습니다.";
                }
                Toast.makeText(this, said, Toast.LENGTH_LONG).show();
            });
        }).start();
    }

    private static Uri form(String report) {
        final int log = report.indexOf(Starter.LAST) + Starter.LAST.length();
        final String head = report.substring(0, log);
        String tail = report.substring(log), cut = "";
        for (; ; ) {  // GitHub forgets a longer one while the user logs in: the oldest lines go first
            final Uri u = Uri.parse("https://github.com/qoqoqi/android-frame-interpolation/issues/new").buildUpon().appendQueryParameter("template", "problem.yml")
                    .appendQueryParameter("title", Build.MODEL + ": ").appendQueryParameter("device", Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE)
                    .appendQueryParameter("diag", head + cut + tail).build();
            final int line = tail.indexOf('\n');
            if (u.toString().length() < 4500 || line < 0) return u;
            tail = tail.substring(line + 1);
            cut = "(앞부분 생략)\n";
        }
    }

    private static String right(String name, boolean on, String about) {
        return name + ": " + (on ? "있음" : "없음") + "\n" + about;
    }

    private int wide() {
        return Math.min(getResources().getDisplayMetrics().widthPixels, Ui.dp(col, 640));
    }

    @Override
    public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        col.getLayoutParams().width = wide();
        col.requestLayout();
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

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        wake(i);
    }

    /**
     * The PC tool starts this activity to register, but it is exported, so any app can send the same intent. The extra
     * is only a wake-up: whether registration may start is decided by the token file the tool wrote over adb shell
     * (Starter.wakeEnroll), never by the intent itself.
     */
    private void wake(Intent i) {
        if (!i.hasExtra("enroll")) return;
        i.removeExtra("enroll");
        Starter.wakeEnroll(getApplicationContext());
    }

    private void radio(String s, int m) {
        RadioButton r = new RadioButton(this);
        r.setId(100 + m);
        r.setText(s);
        r.setTextSize(17);
        r.setTextColor(Ui.TEXT);
        r.setButtonTintList(Ui.tint());
        r.setMinHeight(Ui.dp(mode, 48));
        mode.addView(r, new RadioGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
    }

    private void updateLatencySwitches() {
        boolean wasFilling = filling;
        filling = true;
        stable.setChecked(Link.stable());
        lowLatency.setChecked(Link.lowLatency());
        filling = wasFilling;
    }

    private Switch toggle(LinearLayout into, String s, String about, String key, boolean on) {
        Switch w = new Switch(this);
        w.setText(s);
        w.setTextSize(17);
        w.setTextColor(Ui.TEXT);
        w.setMinHeight(Ui.dp(into, 48));
        w.setChecked(on);
        w.setThumbTintList(Ui.tint());
        w.setOnCheckedChangeListener((v, c) -> {
            if (filling) return;
            Link.set(key, c);
            if ("stable".equals(key) || "lowLatency".equals(key)) updateLatencySwitches();
        });
        into.addView(w, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        into.addView(Ui.text(this, about, 13, Ui.DIM));
        return w;
    }

    @Override
    protected void onResume() {
        super.onResume();
        Starter.tidyWireless(this);
        Starter.checkRevoke(this);
        new Thread(() -> keyed = Adb.hasKey()).start();
        if (!Link.alive() && !Starter.busy) Starter.schedule(this);
        poll.run();
    }

    @Override
    protected void onPause() {
        super.onPause();
        main.removeCallbacks(poll);
    }

    private final Runnable poll = new Runnable() {
        @Override
        public void run() {
            refresh();
            main.postDelayed(this, 1000);
        }
    };

    private void refresh() {
        final boolean known = Starter.enrolled();
        filling = true;  // the tile may have changed it
        mode.check(100 + Link.mode());
        auto.setChecked(known && Link.auto());
        updateLatencySwitches();
        filling = false;
        final int n = Link.games().size();
        games.setText(n == 0 ? "게임 고르기" : "게임 고르기 (" + n + "개 선택됨)");
        final String v = Update.newest(this);
        fresh.setVisibility(v == null ? View.GONE : View.VISIBLE);
        if (v != null) {
            freshTitle.setText("새 버전이 나왔습니다: " + v);
            freshHow.setText("지금 쓰는 버전은 " + Update.installed(this) + "입니다. " + (Update.problem.isEmpty() ? "GitHub에서 받은 뒤 안드로이드가 설치할지 묻습니다. 설정과 자동 연결 등록은 그대로 남습니다." : Update.problem));
            final boolean waiting = Update.waiting();
            update.setText(waiting ? "설치 승인 대기 중" : Update.busy ? "받는 중" : "지금 업데이트");
            update.setEnabled(!Update.busy && !waiting);
        }
        check.setEnabled(!Update.checking && !Update.busy);
        check.setText(Update.checking ? "확인하는 중" : "업데이트 확인");
        updNow.setText("지금 쓰는 버전: " + Update.installed(this) + (Update.checking ? "" : Update.checked.equals("same") ? "\n최신 버전입니다."
                : Update.checked.equals("offline") ? "\n확인하지 못했습니다. 인터넷 연결을 확인하세요." : Update.checked.equals("newer") ? "\n새 버전이 있습니다. 맨 위에서 업데이트하세요." : ""));
        final Bundle s = Link.statusCached(this::refresh);  // fetched off the main thread; refresh again when it lands
        auto.setEnabled(known);
        autoAbout.setText(known ? "기기를 켠 뒤 와이파이에 연결되면 알아서 준비합니다. 무선 디버깅을 잠깐 켰다가 끕니다." : "'PC 없이 등록'이나 PC의 설치도구로 자동 연결을 등록하면 쓸 수 있습니다.");
        withdraw.setVisibility(known ? View.VISIBLE : View.GONE);
        withdraw.setEnabled(!Starter.busy);
        trust.setVisibility(!known && keyed ? View.VISIBLE : View.GONE);
        trust.setEnabled(!Starter.busy);
        rightsNow.setText("보간 프로그램 " + (s != null ? "\u2713" : "\u2013") + "  \u00B7  자동 연결 등록 " + (known ? "\u2713" : "\u2013")
                + "  \u00B7  시스템 설정 변경 " + (Starter.allowed(this) ? "\u2713" : "\u2013") + "  \u00B7  다른 앱 위에 표시 " + (Settings.canDrawOverlays(this) ? "\u2713" : "\u2013"));
        rights.setText(String.join("\n\n",
                right("보간 프로그램 (adb 권한)", s != null, "화면을 읽고 보간한 화면을 띄웁니다. 이 앱의 요청만 받고, 기기를 끄거나 앱을 지우면 끝납니다. USB 디버깅이 꺼지거나 다시 시작되어도 끝납니다."),
                right("자동 연결용 adb 열쇠", known || keyed, "adb로 할 수 있는 일을 모두 할 수 있는 강한 열쇠입니다. 이 앱은 정해 둔 몇 가지 명령(설정 변경 권한 받기, 보간 프로그램 시작, 그 기록 읽기)에만 씁니다. 안드로이드 키 저장소에 있어 파일로 꺼낼 수 없습니다."),
                right("시스템 설정 변경", Starter.allowed(this), "자동으로 연결할 때 무선 디버깅을 잠깐 켰다 끄는 데 씁니다."),
                right("다른 앱 위에 표시", Settings.canDrawOverlays(this), "프레임 표시창을 손가락으로 옮기는 데 씁니다."),
                right("네트워크", true, "이 기기의 adb에 접속하" + "고, '업데이트 확인'이나 '지금 업데이트'를 누를 때만 GitHub에서 새 버전을 확인하고 받는" + " 데만 씁니다. 화면이나 정보를 밖으로 보내지 않습니다.")));
        help.setVisibility(s == null ? View.VISIBLE : View.GONE);
        if (s == null) {
            how.setText(known ? "와이파이에 연결되어 있으면 '지금 연결'을 누르세요. '자동으로 연결'이 켜져 있으면 기기를 켠 뒤 저절로 연결됩니다."
                    : "처음 한 번 등록해야 합니다. 'PC 없이 등록'을 누르면 무선 디버깅의 페어링 코드로 이 기기만으로 등록합니다(와이파이 필요). PC가 있으면 프레임보간 설치도구로도 할 수 있습니다.");
            connect.setVisibility(known ? View.VISIBLE : View.GONE);
            // also when the device has forgotten the key ("처음 등록을 다시 해 주세요")
            final boolean again = known && Starter.problem.contains("등록을 다시");
            pair.setVisibility(!known || again ? View.VISIBLE : View.GONE);
            pair.setText(again ? "PC 없이 다시 등록" : "PC 없이 등록");
            pair.setEnabled(!Starter.busy);
            connect.setEnabled(!Starter.busy);
            if (Starter.busy) say("연결하는 중", known || !Starter.step.isEmpty() ? Starter.step : "화면에 뜬 창에서 '항상 허용'을 선택하세요.", Ui.TEXT);
            else say("연결되지 않음", Starter.problem.isEmpty() ? "보간을 켜려면 먼저 연결해야 합니다." : Starter.problem, Ui.WARN);
        } else if (!s.getBoolean("running")) {
            final String why = s.getString("message", "");
            if (Link.mode() == Broker.OFF) say("꺼짐", "연결되어 있습니다.", Ui.TEXT);
            else if (!why.isEmpty()) say("켜지 못함", why, Ui.WARN);
            else if (Link.mode() == Broker.ON) say("켜는 중", "", Ui.TEXT);
            else say("대기 중", n == 0 ? "아직 고른 게임이 없습니다." : "선택한 게임이 앞에 오면 켜집니다.", Ui.TEXT);
        } else {
            final String stat = s.getString("stat", "");
            final int heat = s.getInt("heat");
            final String hot = heat == 2 ? "\n기기가 뜨겁습니다. 120Hz를 유지하고 있습니다." : heat == 1 ? "\n기기가 뜨거워 화면이 60Hz로 제한되었습니다." : "";
            final double in = Link.number(stat, "in_fps"), out = Link.number(stat, "out_fps");
            if (Link.number(stat, "rest") == 1) say("쉬는 중", "화면이 이미 부드러워서 보간하지 않습니다." + hot, Ui.ACCENT);
            else if (in >= 10) say(String.format(Locale.KOREA, "켜짐  %.0f → %.0f fps", in, out), String.format(Locale.KOREA, "화면 지연 %.0f ms, 늦은 프레임 %.1f%%",
                    Link.number(stat, "stamp_to_real_ms"), Link.number(stat, "late")) + hot, Ui.ACCENT);
            else say("켜짐", "화면이 움직이면 보간합니다." + hot, Ui.ACCENT);
        }
    }

    private void say(String a, String b, int color) {
        state.setText(a);
        state.setTextColor(color);
        detail.setText(b);
    }
}
