package local.fg.control;

import static local.fg.control.Lang.t;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Insets;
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
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;

/**
 * Four pages beside (or, on a narrow screen, above) one place that always says how things stand. Handhelds are wide and
 * low, so the state and the way around stay in view on the left while a page scrolls on the right.
 */
public class MainActivity extends Activity {
    private static final int HOME = 0, PICTURE = 1, LAB = 2, CONNECTION = 3, APP = 4;
    private static final String[][] PAGES = {{"홈", "Home"}, {"화질", "Picture"}, {"실험실", "Lab"}, {"연결", "Connection"}, {"앱 정보", "About"}};
    private static final int MODE = 100, PACE = 200, PICK = 1;
    private static final int[] MODES = {Broker.OFF, Broker.GAMES, Broker.ON};  // the order on the screen

    private final Handler main = new Handler(Looper.getMainLooper());
    private volatile boolean keyed;  // the app still holds its adb key
    private boolean wide, filling;
    private int page = HOME;

    private Ui.Frames frames;
    private TextView state, detail;
    private ScrollView scroll;
    private final Button[] tabs = new Button[PAGES.length];
    private final LinearLayout[] pages = new LinearLayout[PAGES.length];

    // home
    private LinearLayout fresh, help, helpRows, viaPc, advice;
    private TextView freshTitle, freshHow, helpTitle, helpHow, adviceTitle, adviceHow, modeAbout;
    private Button update, connect, adviceFix;
    private Ui.Row helpUsb, helpWifi;
    private RadioGroup mode, pace;
    private Button games;
    private LinearLayout icons;
    private Set<String> shown;
    // lab
    private final Map<String, Switch> lab = new HashMap<>();  // by the names in Options.LAB
    private TextView labOff;
    private Switch even;  // on the picture page, but one of the experiments needs it
    private Button leave, fetch, pick, back;
    private TextView engineNow;
    private LinearLayout tries;  // the switches the trial engine brings
    private String triesOf;      // whose they are
    // connection
    private Ui.Row[] rows;
    private static final Health.Need[] NEEDS = {Health.Need.REGISTERED, Health.Need.USB, Health.Need.WIFI, Health.Need.KEY, Health.Need.NOTICE, Health.Need.BATTERY};
    private Switch auto;
    private TextView dropped, pcFallback, rights, paceAbout, updNow;
    private Button reconnect, withdraw, trust, check;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        Starter.prepareFolder(this);
        Ui.window(this);
        getWindow().setDecorFitsSystemWindows(false);
        getWindow().setStatusBarColor(0);
        getWindow().setNavigationBarColor(0);
        if (b != null) page = b.getInt("page");
        build();
        wake(getIntent());
    }

    @Override
    protected void onSaveInstanceState(Bundle b) {
        super.onSaveInstanceState(b);
        b.putInt("page", page);
    }

    @Override
    public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        if (Ui.wide(this) != wide) {
            build();
            refresh();
        }
    }

    // ---- the frame around the pages ----

    private void build() {
        wide = Ui.wide(this);
        shown = null;
        frames = new Ui.Frames(this);
        state = Ui.bold(this, "", wide ? 22 : 20, Ui.TEXT);
        state.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        detail = Ui.text(this, "", 14, Ui.DIM);

        final LinearLayout body = Ui.column(this);
        for (int i = 0; i < pages.length; ++i) body.addView(pages[i] = Ui.column(this));
        home(pages[HOME]);
        picture(pages[PICTURE]);
        lab(pages[LAB]);
        connection(pages[CONNECTION]);
        app(pages[APP]);
        scroll = new ScrollView(this);
        scroll.setDefaultFocusHighlightEnabled(false);  // with a gamepad the whole page would turn grey
        scroll.setFillViewport(true);
        final int p = Ui.dp(this, wide ? 28 : 20);
        body.setPadding(p, Ui.dp(this, 20), p, Ui.dp(this, 32));
        final FrameLayout left = new FrameLayout(this);
        left.addView(body, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        scroll.addView(left);

        final LinearLayout all = new LinearLayout(this);
        final LinearLayout now = Ui.column(this), ways = new LinearLayout(this);
        now.addView(frames, new LinearLayout.LayoutParams(Ui.dp(this, 132), Ui.dp(this, wide ? 34 : 26)));
        now.addView(state);
        now.addView(detail);
        Ui.gap(state, wide ? 14 : 10);
        Ui.gap(detail, 2);
        for (int i = 0; i < tabs.length; ++i) {
            final int k = i;
            final Button t = tabs[i] = Ui.button(this, ways, t(PAGES[i][0], PAGES[i][1]), false);
            t.setBackground(Ui.press(this, 0, Ui.FIELD, 10));
            t.setMinWidth(0);
            t.setMinimumWidth(0);
            t.setOnClickListener(v -> go(k));
            final LinearLayout.LayoutParams l = (LinearLayout.LayoutParams) t.getLayoutParams();
            l.topMargin = wide ? Ui.dp(this, 2) : 0;
            if (wide) {
                l.width = ViewGroup.LayoutParams.MATCH_PARENT;
                t.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
                t.setPadding(Ui.dp(this, 14), 0, Ui.dp(this, 14), 0);
            } else {
                l.width = 0;
                l.weight = 1;
                t.setPadding(0, 0, 0, 0);
            }
        }
        if (wide) {
            ways.setOrientation(LinearLayout.VERTICAL);
            final LinearLayout rail = Ui.column(this);
            final int r = Ui.dp(this, 16);
            rail.setPadding(r, Ui.dp(this, 20), r, r);
            now.setPadding(Ui.dp(this, 14), 0, 0, 0);
            rail.addView(now);
            rail.addView(ways);
            Ui.gap(ways, 18);
            final ScrollView s = new ScrollView(this);  // for large text on a low screen
            s.setDefaultFocusHighlightEnabled(false);
            s.setFillViewport(true);
            s.setBackgroundColor(Ui.RAIL);
            s.addView(rail);
            all.addView(s, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));
            rail.setMinimumWidth(Ui.dp(this, 232));
            now.setLayoutParams(new LinearLayout.LayoutParams(Ui.dp(this, 200), ViewGroup.LayoutParams.WRAP_CONTENT));
            all.addView(scroll, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1));
            around(all, i -> {
                s.setPadding(i.left, i.top, 0, i.bottom);
                scroll.setPadding(0, i.top, i.right, i.bottom);
            });
        } else {
            all.setOrientation(LinearLayout.VERTICAL);
            now.setPadding(p, Ui.dp(this, 16), p, Ui.dp(this, 14));
            now.setBackgroundColor(Ui.RAIL);
            all.addView(now, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            all.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
            final int r = Ui.dp(this, 8);
            ways.setPadding(r, r, r, r);
            ways.setBackgroundColor(Ui.RAIL);
            around(all, i -> {
                now.setPadding(p + i.left, Ui.dp(this, 16) + i.top, p + i.right, Ui.dp(this, 14));
                scroll.setPadding(i.left, 0, i.right, 0);
                ways.setPadding(r + i.left, r, r + i.right, r + i.bottom);
            });
            all.addView(ways, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }
        setContentView(all);
        go(page);
    }

    /** Whether a page has the width for a button beside its explanation. */
    private boolean roomy() {
        return wide && getResources().getConfiguration().screenWidthDp >= 760;
    }

    /** The rail reaches the edges of the screen; what is in it keeps clear of the system's bars and of a camera hole. */
    private static void around(View all, java.util.function.Consumer<Insets> set) {
        all.setOnApplyWindowInsetsListener((v, w) -> {
            set.accept(w.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout()));
            return WindowInsets.CONSUMED;
        });
    }

    private void go(int to) {
        if (page != to) scroll.scrollTo(0, 0);
        page = to;
        for (int i = 0; i < tabs.length; ++i) {
            Ui.show(pages[i], i == to);
            tabs[i].setSelected(i == to);
            tabs[i].setTypeface(i == to ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        }
    }

    @Override
    public void onBackPressed() {
        if (page != HOME) go(HOME);
        else super.onBackPressed();
    }

    // ---- home: what to do next, and when it runs ----

    private void home(LinearLayout in) {
        fresh = Ui.panel(this, in);
        freshTitle = Ui.bold(this, "", 17, Ui.TEXT);
        freshTitle.setAccessibilityHeading(true);
        fresh.addView(freshTitle);
        freshHow = Ui.note(this, fresh, "", 4);
        final LinearLayout both = Ui.line(this);
        fresh.addView(both);
        Ui.gap(both, 14);
        update = Ui.button(this, both, "", true);
        update.setOnClickListener(v -> {
            new Thread(() -> Update.install(getApplicationContext())).start();
            update.setEnabled(false);
        });
        final Button page = Ui.button(this, both, t("달라진 점 보기", "See what changed"), false);
        ((LinearLayout.LayoutParams) page.getLayoutParams()).leftMargin = Ui.dp(this, 10);
        page.setOnClickListener(v -> {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(Update.PAGE)));
            } catch (ActivityNotFoundException e) {
                Toast.makeText(this, t("브라우저가 없습니다. PC에서 ", "No browser found. On a PC, open ") + Update.PAGE + t(" 을 여세요.", "."), Toast.LENGTH_LONG).show();
            }
        });

        help = Ui.panel(this, in);
        helpTitle = Ui.bold(this, "", 18, Ui.TEXT);
        helpTitle.setAccessibilityHeading(true);
        help.addView(helpTitle);
        helpHow = Ui.note(this, help, "", 4);
        helpRows = Ui.column(this);
        help.addView(helpRows);
        Ui.gap(helpRows, 6);
        helpUsb = new Ui.Row(this, helpRows, Health.Need.USB, "!", roomy());
        helpWifi = new Ui.Row(this, helpRows, Health.Need.WIFI, "!", roomy());
        connect = Ui.button(this, help, t("지금 연결", "Connect now"), true);
        connect.setOnClickListener(v -> recover());
        viaPc = Ui.column(this);
        help.addView(viaPc);
        Ui.gap(viaPc, 18);
        viaPc.addView(Ui.bold(this, t("Windows PC로 하기", "With a Windows PC"), 15, Ui.TEXT));
        Ui.note(this, viaPc, t("USB 케이블로 기기를 PC에 연결하세요. GitHub 릴리스의 zip을 PC에 풀고 '프레임보간 설치도구'에서 ‘지금 USB로 연결’을 누르세요. 와이파이가 없거나 위 방법이 안 될 때 쓰세요.", "Connect the device to the PC with a USB cable. Unpack the zip from the GitHub release on the PC, run the installer in it and press ‘Connect over USB now’. Use this without Wi-Fi, or when the way above does not work."), 2);

        advice = Ui.panel(this, in);
        adviceTitle = Ui.bold(this, "", 16, Ui.TEXT);
        advice.addView(adviceTitle);
        adviceHow = Ui.note(this, advice, "", 4);
        final LinearLayout two = Ui.line(this);
        advice.addView(two);
        Ui.gap(two, 14);
        adviceFix = Ui.button(this, two, "", false);
        final Button later = Ui.button(this, two, t("닫기", "Close"), false);
        ((LinearLayout.LayoutParams) later.getLayoutParams()).leftMargin = Ui.dp(this, 10);
        later.setOnClickListener(v -> {
            Link.prefs.edit().putLong("adviceHidden", System.currentTimeMillis()).apply();
            refresh();
        });

        final TextView when = Ui.bold(this, t("언제 켤까요", "When to turn on"), 18, Ui.TEXT);
        when.setAccessibilityHeading(true);
        in.addView(when);
        Ui.gap(when, 18);
        mode = Ui.choice(this, in, MODE, t("끄기", "Off"), t("고른 게임만", "Chosen games"), t("항상 켜기", "Always on"));
        modeAbout = Ui.note(this, in, "", 8);
        mode.setOnCheckedChangeListener((g, id) -> {
            if (filling || id < MODE) return;
            Link.mode(MODES[id - MODE]);
            refresh();
        });
        final LinearLayout line = Ui.line(this);
        in.addView(line);
        Ui.gap(line, 16);
        games = Ui.button(this, line, t("게임 고르기", "Choose games"), false);
        games.setOnClickListener(v -> startActivity(new Intent(this, GamesActivity.class)));
        icons = new LinearLayout(this);
        final LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        l.leftMargin = Ui.dp(this, 14);
        line.addView(icons, l);

        Ui.section(this, in, t("게임하는 동안", "While you play"));
        toggle(in, t("프레임 표시창", "Frame rate window"), t("보간된 초당 프레임 수를 게임 위에 보여 줍니다. 끌어서 옮길 수 있습니다.", "Shows the interpolated frames per second on top of the game. Drag it to move it."), "fps", Link.fps());
        toggle(in, t("간단 표기", "Compact"), t("프레임 표시창을 작게 줄여 지금 화면의 fps와 보간 여부만 보여 줍니다. 앞의 점이 청록색이면 보간 중, 회색이면 보간하지 않는 중입니다.", "Makes the frame rate window small: only the frames per second on screen and whether it interpolates. A teal dot in front means interpolating, a grey one means not."), "fpsSmall", Link.fpsSmall());
        toggle(in, t("120Hz 유지", "Keep 120 Hz"), t("시스템이 화면을 60Hz로 묶으면 60fps 게임은 보간되지 않습니다. 켜 두면 120Hz를 지키지만 더 뜨거울 수 있습니다.", "When the system holds the screen at 60 Hz, 60 fps games are not interpolated. This keeps 120 Hz, but the device may get hotter."), "hold", Link.hold());
        toggle(in, t("60fps 이하 게임은 120Hz로", "120 Hz for games up to 60 fps"), t("144Hz나 165Hz 화면에서는 60fps가 고르게 나뉘지 않아 끊겨 보입니다. 켜 두면 60fps 이하 게임을 보간하는 동안만 화면을 120Hz로 맞춥니다. 120Hz 이하 화면에서는 아무 일도 하지 않습니다.", "60 fps does not fit evenly into a 144 or 165 Hz screen and looks jerky. This sets the screen to 120 Hz, only while a game of 60 fps or less is interpolated. It does nothing on screens up to 120 Hz."), "pin", Link.pin());
    }

    /** A rendered action may be stale when the network or broker changes; resolve it again when pressed. */
    private void recover() {
        switch (Recovery.step(this)) {
            case REGISTER: Health.fix(this, Health.Need.REGISTERED); break;
            case USB: Health.fix(this, Health.Need.USB); break;
            case WIFI: Health.fix(this, Health.Need.WIFI); break;
            case RETRY:
                Link.again();
                new Thread(() -> Starter.start(getApplicationContext())).start();
                break;
            case LIVE:
            case BUSY:
                break;
        }
        main.postDelayed(this::refresh, 100);
    }

    private static String recoveryButton(RecoveryStep step) {
        switch (step) {
            case REGISTER: return t("이 기기에서 등록하기", "Register on this device");
            case USB: return t("개발자 옵션 열기", "Open developer options");
            case WIFI: return t("와이파이 설정 열기", "Open Wi-Fi settings");
            case RETRY: return t("지금 연결", "Connect now");
            case BUSY: return t("연결하는 중", "Connecting");
            default: return t("연결됨", "Connected");
        }
    }

    // ---- picture ----

    private void picture(LinearLayout in) {
        Ui.heading(this, in, t("화질과 지연", "Picture and latency"));
        Ui.note(this, in, t("처음 값 그대로 써도 됩니다. 화면이 걸리거나 조작이 늦게 느껴질 때 바꿔 보세요.", "The defaults are fine. Change these when the picture stutters or the controls feel slow."), 4);
        Ui.section(this, in, t("우선할 것", "What comes first"));
        pace = Ui.choice(this, in, PACE, t("자동", "Auto"), t("저지연 모드", "Low latency"), t("안정 우선", "Stability"));
        paceAbout = Ui.note(this, in, "", 8);
        pace.setOnCheckedChangeListener((g, id) -> {
            if (filling || id < PACE) return;
            Link.pace(id == PACE + 2, id == PACE + 1);
            refresh();
        });
        even = toggle(in, t("간격 고르게", "Even spacing"), t("게임 프레임이 들쭉날쭉 들어와도 일정한 박자로 보여 줍니다. 그럴 때만 지연이 최대 8 ms(120Hz 기준) 늘어납니다.", "Shows frames at a steady pace even when the game delivers them unevenly. Only then does latency grow, by up to 8 ms (at 120 Hz)."), "even", Link.chosen("even"));
        Ui.section(this, in, t("부담", "Load"));
        toggle(in, t("가벼운 처리", "Light processing"), t("GPU 부담을 항상 줄입니다. 화질은 조금 떨어집니다. 켜면 실험실에서는 해상도 줄여 처리만 적용됩니다.", "Always lowers the GPU load. The picture gets a little worse. While it is on, only Reduced size works in the Lab."), "light", Link.chosen("light"));
        toggle(in, t("밀릴 때만 가벼운 처리", "Light processing when needed"), t("프레임이 밀릴 때만 잠시 가벼운 처리로 바꿉니다. 그동안에는 새 보간 방식과 HUD 보호가 적용되지 않습니다. 그 화질을 계속 유지하려면 꺼 두세요.", "Changes to light processing for a while, only when frames fall behind. The new method and HUD protection do not apply during that time. Turn this off to always keep their picture."), "ease", Link.chosen("ease"));
        Ui.section(this, in, t("화면", "Screen"));
        toggle(in, t("제스처 바 숨기기", "Hide the gesture bar"), t("보간하는 동안 화면 아래 제스처 바를 숨겨 프레임이 늦게 나오지 않게 합니다. 게임을 마치고 홈으로 왔을 때 배경화면이 검게 나오면 꺼 보세요.", "Hides the gesture bar at the bottom while interpolating, so that frames are not shown late. If the wallpaper is black when you return home from a game, try turning this off."), "bar", Link.chosen("bar"));
    }

    // ---- lab: what is still being tried ----

    private void lab(LinearLayout in) {
        Ui.heading(this, in, t("실험실", "Lab"));
        Ui.note(this, in, t("아직 시험하고 있는 기능입니다. 처음에는 모두 꺼져 있습니다. 게임에 따라 더 나빠질 수도 있으니, 이상하면 끄세요.", "Features still being tested. All are off at first. Some games may look worse with them, so turn them off if something looks wrong."), 4);
        labOff = Ui.note(this, in, "", 4);
        labOff.setTextColor(Ui.WARN);
        experiment(in, "fine", t("새 보간 방식", "New method"), t("움직이는 물체의 윤곽과 고정된 글자를 더 잘 지키면서 GPU도 조금 덜 씁니다. 아주 가는 물체나 같은 무늬가 반복되는 화면은 끄는 편이 나을 수 있습니다.", "Keeps the outlines of moving objects and fixed text cleaner and uses a little less GPU. Very thin objects or repeating patterns may look better with it off."));
        experiment(in, "more", t("30fps 게임을 120fps로", "30 fps games to 120 fps"), t("30~45fps 게임에서 화면 주사마다 새 그림을 보여 줍니다. 조작 반응이 화면 한 번 바뀌는 시간(120Hz에서 약 8ms)만큼 늦어지고 GPU를 조금 더 씁니다. 새 보간 방식과 간격 고르게가 필요해서 함께 켜집니다.", "Shows a new picture at every screen refresh in games that run at 30 to 45 fps. Controls respond one refresh later (about 8 ms at 120 Hz) and it uses a little more GPU. It needs the New method and Even spacing, which are turned on with it."));
        experiment(in, "small", t("해상도 줄여 처리", "Reduced size"), t("화면보다 작은 크기로 보간한 뒤 화면에 맞게 늘려 보여 줍니다. 화면 전체가 조금 부드러워지는 대신 GPU 부담이 크게 줄어듭니다. 태블릿처럼 화면이 큰 기기에서 프레임이 두 배로 늘지 않을 때 켜 보세요.", "Interpolates at a smaller size and stretches the result to the screen. The whole picture gets a little softer, but the GPU load drops a lot. Try it on devices with a large screen, such as tablets, when the frame rate does not double."));
        experiment(in, "hud", t("HUD 보호", "HUD protection"), t("고정된 글자와 HUD의 찢어짐을 줄입니다. GPU를 조금 더 씁니다. 새 보간 방식에는 비슷한 기능이 들어 있어 함께 쓸 수 없습니다.", "Reduces tearing of fixed text and HUD. Uses a little more GPU. The New method has something similar built in, so the two cannot be used together."));
        leave = Ui.button(this, in, t("실험 기능 모두 끄기", "Turn all of these off"), false);
        leave.setOnClickListener(v -> {
            Link.leaveLab();
            refresh();
        });

        Ui.section(this, in, t("시험 엔진", "Trial engine"));
        Ui.note(this, in, t("보간하는 부분만 새것으로 바꿔 봅니다. 앱을 다시 설치하지 않고, 언제든 되돌릴 수 있습니다. 이 앱을 만든 사람이 서명한 엔진만 받습니다.", "Tries a newer version of just the interpolation. No new app is installed, and you can go back at any time. Only engines signed by the maker of this app are accepted."), 4);
        engineNow = Ui.note(this, in, "", 10);
        tries = Ui.column(this);
        triesOf = null;
        in.addView(tries);
        fetch = Ui.button(this, in, t("시험 엔진 받기", "Get the trial engine"), false);
        fetch.setOnClickListener(v -> {
            new Thread(() -> Trial.fetch(getApplicationContext())).start();
            main.postDelayed(this::refresh, 100);
        });
        pick = Ui.button(this, in, t("파일에서 넣기", "Use a file"), false);
        pick.setOnClickListener(v -> {
            try {
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK);
            } catch (ActivityNotFoundException e) {
                Toast.makeText(this, t("파일을 고르는 앱이 없습니다.", "There is no app to choose a file with."), Toast.LENGTH_LONG).show();
            }
        });
        back = Ui.button(this, in, t("원래 엔진으로 되돌리기", "Go back to the app's engine"), false);
        back.setOnClickListener(v -> {
            Trial.drop(getApplicationContext(), "");
            refresh();
        });
    }

    @Override
    protected void onActivityResult(int code, int result, Intent i) {
        super.onActivityResult(code, result, i);
        if (code != PICK || result != RESULT_OK || i == null || i.getData() == null) return;
        final Uri from = i.getData();
        final android.content.Context c = getApplicationContext();
        new Thread(() -> Trial.take(c, () -> {
            try (java.io.InputStream in = c.getContentResolver().openInputStream(from)) {
                if (in == null) throw new java.io.IOException(t("파일을 열지 못했습니다.", "Could not open the file."));
                return Pack.read(in, Pack.MAX);
            }
        })).start();
    }

    /** Which engine it is, and the switches it brings. */
    private void engine(String used) {
        final Pack p = Trial.pack;
        final String is = p == null ? "" : p.id;
        if (!is.equals(triesOf)) {
            triesOf = is;
            tries.removeAllViews();
            if (p != null) for (Pack.Try x : p.tries) {
                final Switch w = Ui.toggle(this, tries, t(x.korean, x.english), t("이 시험 엔진에만 있는 스위치입니다.", "A switch only this trial engine has."), Link.prefs.getBoolean(Trial.PREFIX + x.key, false));
                w.setOnCheckedChangeListener((v, c) -> Link.set(Trial.PREFIX + x.key, c));
            }
        }
        final String about = p == null ? "" : t(p.korean, p.english);
        Ui.say(engineNow, (p == null ? t("지금은 앱에 든 엔진을 씁니다.", "The engine in the app is in use.") : t("지금 엔진: ", "Engine: ") + p.name
                + (used == null ? t(" (연결되면 적용됩니다)", " (applies once connected)") : used.equals(p.name) ? "" : t(" (적용하는 중)", " (being applied)")) + (about.isEmpty() ? "" : "\n" + about))
                + (Trial.problem.isEmpty() ? "" : "\n" + Trial.problem));
        engineNow.setTextColor(Trial.problem.isEmpty() ? Ui.DIM : Ui.WARN);
        Ui.say(fetch, Trial.busy ? t("받는 중", "Downloading") : t("시험 엔진 받기", "Get the trial engine"));
        fetch.setEnabled(!Trial.busy);
        pick.setEnabled(!Trial.busy);
        Ui.show(back, p != null);
    }

    private void experiment(LinearLayout in, String key, String name, String about) {
        final Switch w = Ui.toggle(this, in, name, about, Link.chosen(key));
        lab.put(key, w);
        w.setOnCheckedChangeListener((v, c) -> {
            if (filling) return;
            choose(key, c);
            refresh();
        });
    }

    /** Turns a choice on or off that others depend on, and says which of them changed with it. */
    private void choose(String key, boolean v) {
        final StringBuilder on = new StringBuilder(), off = new StringBuilder();
        for (Map.Entry<String, Boolean> e : Link.experiment(key, v).entrySet()) {
            final StringBuilder b = e.getValue() ? on : off;
            b.append(b.length() == 0 ? "" : ", ").append((e.getKey().equals("even") ? even : lab.get(e.getKey())).getText().toString().split("\n")[0]);
        }
        if (on.length() + off.length() > 0) Toast.makeText(this, (on.length() > 0 ? t("함께 켬: ", "Also turned on: ") + on : "") + (on.length() > 0 && off.length() > 0 ? "\n" : "")
                + (off.length() > 0 ? t("함께 끔: ", "Also turned off: ") + off : ""), Toast.LENGTH_LONG).show();
    }

    // ---- connection ----

    private void connection(LinearLayout in) {
        Ui.heading(this, in, t("연결", "Connection"));
        dropped = Ui.note(this, in, "", 4);
        reconnect = Ui.button(this, in, t("지금 연결", "Connect now"), true);
        reconnect.setOnClickListener(v -> recover());
        pcFallback = Ui.note(this, in, t("와이파이가 없으면 USB로 Windows PC에 연결하고 설치도구의 ‘지금 USB로 연결’을 누르세요.", "Without Wi-Fi, connect to a Windows PC over USB and press ‘Connect over USB now’ in the installer."), 6);
        final LinearLayout list = Ui.column(this);
        in.addView(list);
        Ui.gap(list, 10);
        rows = new Ui.Row[NEEDS.length];
        for (int i = 0; i < NEEDS.length; ++i) rows[i] = new Ui.Row(this, list, NEEDS[i], "!", roomy());
        auto = toggle(in, t("자동으로 연결", "Connect automatically"), t("기기를 켠 뒤나 연결이 끊긴 뒤 와이파이에서 스스로 연결합니다. 무선 디버깅을 잠깐 켰다가 끕니다.", "Connects by itself over Wi-Fi after the device starts or the connection is lost. Turns wireless debugging on for a moment and off again."), "auto", false);
        auto.setOnCheckedChangeListener((v, c) -> {
            if (filling) return;
            Link.set("auto", c);
            Starter.autoChanged(this, c);
            refresh();
        });

        Ui.section(this, in, t("등록과 권한", "Registration and permissions"));
        final LinearLayout more = Ui.fold(this, in, t("앱이 가진 권한 보기", "See what the app may do"));
        rights = Ui.text(this, "", 14, Ui.TEXT);
        more.addView(rights);
        Ui.gap(rights, 12);
        withdraw = Ui.button(this, in, t("등록 해제", "Unregister"), false);
        withdraw.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle(t("등록을 해제할까요?", "Unregister?"))
                .setMessage(t("앱이 스스로 다시 연결하지 않게 하고, 시스템 설정 변경과 다른 앱 위에 표시 권한을 돌려줍니다. 연결 프로그램이 지금 돌고 있지 않으면 다음에 연결될 때 돌려줍니다. 지금 연결은 끊지 않지만, 끊기거나 기기를 다시 켜면 이 기기에서 다시 등록하거나 PC의 설치 도구로 다시 연결해야 합니다. adb 열쇠는 이 앱에 남겨 두어, 다시 등록해도 무선 디버깅의 '페어링된 기기' 목록에 항목이 더 늘지 않습니다. 기기가 이 앱을 아예 믿지 않게 하려면 해제한 뒤 '신뢰 지우기'를 누르세요.", "The app will no longer reconnect by itself, and it gives back the permissions to change system settings and to show over other apps. If the helper is not running now, they are given back at the next connection. The current connection stays, but once it is lost or the device restarts you have to register again on this device or connect with the installer on a PC. The adb key stays in this app, so registering again does not add another entry to 'Paired devices' under Wireless debugging. To make the device stop trusting this app altogether, press 'Forget trust' after unregistering."))
                .setPositiveButton(t("해제", "Unregister"), (d, w) -> new Thread(() -> {
                    Starter.withdraw(getApplicationContext());
                    keyed = Adb.hasKey();
                }).start())
                .setNegativeButton(t("취소", "Cancel"), null).show());
        trust = Ui.button(this, in, t("신뢰 지우기", "Forget trust"), false);
        trust.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle(t("이 앱의 열쇠를 지울까요?", "Delete this app's key?"))
                .setMessage(t("앱이 가진 adb 열쇠를 지웁니다. 다시 등록하려면 새로 페어링해야 하고, 그때 '페어링된 기기' 목록에 fg-control이 새로 생깁니다. 지금 목록에 있는 fg-control 항목은 열쇠가 없으면 쓸모없으니, 이어서 열리는 개발자 옵션에서 무선 디버깅 > 페어링된 기기로 가서 지우세요.", "Deletes the adb key this app holds. To register again you have to pair anew, which adds a new fg-control entry to 'Paired devices'. The fg-control entries in the list now are useless without the key, so delete them under Wireless debugging > Paired devices in the developer options, which open next."))
                .setPositiveButton(t("지우기", "Delete"), (d, w) -> new Thread(() -> {
                    Starter.forgetKey(getApplicationContext());
                    keyed = Adb.hasKey();
                    main.post(() -> {
                        try {
                            startActivity(new Intent(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS));
                        } catch (RuntimeException ignored) {  // no such screen: the user finds it in the settings
                        }
                    });
                }).start())
                .setNegativeButton(t("취소", "Cancel"), null).show());
    }

    // ---- the app itself ----

    private void app(LinearLayout in) {
        Ui.heading(this, in, t("앱 정보", "About"));
        updNow = Ui.note(this, in, "", 4);
        check = Ui.button(this, in, t("업데이트 확인", "Check for updates"), false);
        check.setOnClickListener(v -> {
            Update.check(this, this::refresh);
            refresh();
        });
        Ui.note(this, in, t("누를 때만 GitHub에서 최신 버전 번호를 확인합니다. 기기 정보나 사용 기록은 보내지 않습니다.", "Looks up the newest version number on GitHub only when you press it. No device details or usage data are sent."), 8);
        Ui.section(this, in, t("의견 보내기", "Send feedback"));
        if (!Feedback.FORM.isEmpty()) {
            Ui.note(this, in, t("'로그인 없이 보내기'는 내용을 채운 구글 설문지를 엽니다. 잘 된다는 답도 도움이 됩니다. 답은 만든 사람만 봅니다.", "'Send without signing in' opens a Google form with the details filled in. The form is in Korean, but you can write in English. Hearing that it works helps too. Only the maker of the app sees the answers."), 4);
            Ui.button(this, in, t("로그인 없이 보내기", "Send without signing in"), true).setOnClickListener(v -> feedback());
        }
        Ui.note(this, in, t("'GitHub에 알리기'는 내용을 채운 이슈 화면을 브라우저로 엽니다. GitHub 로그인이 필요하고, 직접 등록해야 올라가며 누구나 볼 수 있습니다.", "'Report on GitHub' opens a new issue with the details filled in, in the browser. You need to be signed in to GitHub. It is posted only when you submit it, and then anyone can read it."), 8);
        Ui.button(this, in, t("GitHub에 알리기", "Report on GitHub"), false).setOnClickListener(v -> tell(true));
        Ui.button(this, in, t("진단 정보 복사", "Copy diagnostics"), false).setOnClickListener(v -> tell(false));
        Ui.note(this, in, t("세 버튼 모두 기기, 화면, 앱 설정, 연결 상태, 마지막 보간의 상태와 최근 오류 기록을 담습니다. 와이파이 이름이나 주소, 일련번호, 화면 내용, 게임 이름은 들어가지 않습니다.", "All three contain the device, screen, app settings, connection state, the state of the last interpolation and recent errors, written in Korean. They do not contain Wi-Fi names or addresses, serial numbers, screen content or game names."), 8);
    }

    /** Shows what would go into the feedback form, then opens it filled in. Google gets it when the form opens, so this asks first. */
    private void feedback() {
        new Thread(() -> {
            final String r = Starter.report(getApplicationContext());
            main.post(() -> {
                if (isFinishing() || isDestroyed()) return;
                new AlertDialog.Builder(this).setTitle(t("이 내용을 채워 설문지를 열까요?", "Open the form with this filled in?"))
                        .setMessage(t("설문지가 열릴 때 아래 내용이 구글로 전달됩니다. 답은 설문지에서 제출을 눌러야 들어갑니다.\n\n", "When the form opens, the content below goes to Google. It counts as an answer only when you submit the form. It is written in Korean for the maker of the app: device, screen, app settings, connection state and recent errors.\n\n") + r)
                        .setPositiveButton(t("열기", "Open"), (d, w) -> {
                            String said = "";
                            try {
                                startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(Feedback.address(Feedback.FORM, Feedback.DEVICE, Feedback.DIAG,
                                        Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + ", 앱 " + Update.installed(this), r, r.indexOf(Starter.LAST) + Starter.LAST.length()))));
                            } catch (ActivityNotFoundException e) {
                                said = t("브라우저가 없습니다.", "No browser found.");
                            } catch (java.io.IOException e) {  // packing into memory: cannot happen
                                said = t("설문지를 열지 못했습니다: ", "Could not open the form: ") + e.getMessage();
                            }
                            if (!said.isEmpty()) Toast.makeText(this, said, Toast.LENGTH_LONG).show();
                        })
                        .setNegativeButton(t("취소", "Cancel"), null).show();
            });
        }).start();
    }

    /** Copies the diagnostics and, for `issue`, opens the form for a new issue filled in with them. Nothing is sent from here. */
    private void tell(boolean issue) {
        new Thread(() -> {
            final String r = Starter.report(getApplicationContext());
            final Uri to = issue ? form(r) : null;
            main.post(() -> {
                getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText(t("진단 정보", "Diagnostics"), r));
                // It is for pasting once, not for keeping: clear it later if it is still ours.
                main.postDelayed(() -> {
                    final ClipboardManager cm = getSystemService(ClipboardManager.class);
                    final ClipData clip = cm.getPrimaryClip();
                    if (clip != null && clip.getItemCount() > 0 && r.equals(String.valueOf(clip.getItemAt(0).getText()))) cm.clearPrimaryClip();
                }, 10 * 60 * 1000);
                String said = issue ? t("전체 기록을 복사해 두었습니다. 진단 정보 칸이 비었거나 앞부분이 빠졌으면 붙여 넣으세요.", "The full log has been copied. Paste it if the diagnostics field is empty or its beginning is missing.") : t("복사했습니다.", "Copied.");
                try {
                    if (issue) startActivity(new Intent(Intent.ACTION_VIEW, to));
                } catch (ActivityNotFoundException e) {
                    said = t("브라우저가 없습니다. 진단 정보를 복사했습니다.", "No browser found. The diagnostics have been copied.");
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

    /** The app is usually open already when the PC tool asks: then the request comes here and not to onCreate. */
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

    private Switch toggle(LinearLayout into, String s, String about, String key, boolean on) {
        final Switch w = Ui.toggle(this, into, s, about, on);
        w.setOnCheckedChangeListener((v, c) -> {
            if (filling) return;
            if (key.equals("even")) choose(key, c);
            else Link.set(key, c);
            refresh();
        });
        return w;
    }

    // ---- how things stand, once a second while the app is open ----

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
        final boolean known = Starter.enrolled(), again = Starter.forgotten() || known && !Starter.allowed(this);
        final RecoveryStep recovery = Recovery.step(this);
        final boolean live = recovery == RecoveryStep.LIVE;
        final Bundle s = Link.statusCached(this::refresh);  // fetched off the main thread; refresh again when it lands
        filling = true;  // the tile may have changed it
        for (int i = 0; i < MODES.length; ++i) if (MODES[i] == Link.mode()) mode.check(MODE + i);
        pace.check(PACE + (Link.stable() ? 2 : Link.lowLatency() ? 1 : 0));
        auto.setChecked(known && !again && Link.auto());
        for (Map.Entry<String, Switch> e : lab.entrySet()) e.getValue().setChecked(Link.chosen(e.getKey()));
        even.setChecked(Link.chosen("even"));
        filling = false;

        // home
        final Set<String> chosen = Link.games();
        Ui.say(modeAbout, Link.mode() == Broker.OFF ? t("보간하지 않습니다.", "No interpolation.") : Link.mode() == Broker.ON ? t("영상과 다른 앱에서도 켜집니다.", "Also on for video and other apps.")
                : chosen.isEmpty() ? t("아직 고른 게임이 없습니다. 아래에서 고르세요.", "No games chosen yet. Choose them below.") : t("고른 게임이 앞에 오면 켜지고, 나가면 꺼집니다.", "Turns on when a chosen game is in front and off when you leave it."));
        Ui.say(games, chosen.isEmpty() ? t("게임 고르기", "Choose games") : t("게임 고르기 (", "Choose games (") + chosen.size() + ")");
        icons(chosen);
        news();
        Ui.show(help, !live);
        if (!live) help(recovery, again);
        advise(live, known && !again);

        // the state, in view on every page
        if (!live) {
            frames.set(false, false);
            switch (recovery) {
                case BUSY: say(t("연결하는 중", "Connecting"), Starter.step.isEmpty() ? t("몇 초 걸립니다.", "This takes a few seconds.") : Starter.step, Ui.TEXT); break;
                case REGISTER: say(t("연결 안 됨", "Not connected"), again ? t("다시 등록하세요.", "Register again.") : t("먼저 한 번 등록하세요.", "Register once first."), Ui.WARN); break;
                case USB: say(t("연결 안 됨", "Not connected"), t("USB 디버깅을 켜세요.", "Turn on USB debugging."), Ui.WARN); break;
                case WIFI: say(t("연결 안 됨", "Not connected"), Link.auto() ? t("와이파이에 연결되면 자동 연결을 시도합니다.", "Will try to connect once Wi-Fi is connected.") : t("와이파이에 연결한 뒤 지금 연결을 누르세요.", "Connect to Wi-Fi, then press Connect now."), Ui.WARN); break;
                default: say(t("연결 안 됨", "Not connected"), Starter.problem.isEmpty() ? t("'지금 연결'을 누르세요.", "Press 'Connect now'.") : Starter.problem, Ui.WARN); break;
            }
        } else if (s == null) {
            frames.set(true, false);
            say(t("연결됨", "Connected"), t("보간 상태 확인 중", "Checking the interpolation"), Ui.TEXT);
        } else if (!s.getBoolean("running")) {
            frames.set(true, false);
            final String why = Lang.told(s.getString("message", ""));
            if (Link.mode() == Broker.OFF) say(t("꺼짐", "Off"), t("연결되어 있습니다.", "Connected."), Ui.TEXT);
            else if (!why.isEmpty()) say(t("켜지 못함", "Could not turn on"), why, Ui.WARN);
            else if (Link.mode() == Broker.ON) say(t("켜는 중", "Turning on"), "", Ui.TEXT);
            else say(t("대기 중", "Waiting"), chosen.isEmpty() ? t("아직 고른 게임이 없습니다.", "No games chosen yet.") : t("고른 게임을 켜면 시작합니다.", "Starts when you open a chosen game."), Ui.TEXT);
        } else {
            final String stat = s.getString("stat", "");
            final int heat = s.getInt("heat");
            final String hot = heat == 2 ? t("\n기기가 뜨겁습니다. 120Hz를 유지하고 있습니다.", "\nThe device is hot. 120 Hz is being kept.") : heat == 1 ? t("\n기기가 뜨거워 화면이 60Hz로 제한되었습니다.", "\nThe device is hot, so the screen is limited to 60 Hz.") : "";
            final double in = Link.number(stat, "in_fps"), out = Link.number(stat, "out_fps");
            final boolean rest = Link.number(stat, "rest") == 1;
            frames.set(true, !rest);
            if (rest) say(t("쉬는 중", "Resting"), t("화면이 이미 부드러워서 보간하지 않습니다.", "The picture is already smooth, so nothing is added.") + hot, Ui.TEXT);
            else if (in >= 10) say(String.format(Locale.ROOT, "%.0f → %.0f fps", in, out), String.format(Locale.ROOT, t("보간 중. 화면 지연 %.0f ms, 늦은 프레임 %.1f%%", "Interpolating. Latency %.0f ms, late frames %.1f%%"),
                    Link.number(stat, "stamp_to_real_ms"), Link.number(stat, "late")) + hot, Ui.ACCENT);
            else say(t("켜짐", "On"), t("화면이 움직이면 보간합니다.", "Interpolates when the picture moves.") + hot, Ui.ACCENT);
        }

        // picture
        Ui.say(paceAbout, Link.lowLatency() ? t("120Hz 화면의 60fps 게임에서 표시 대기 시간을 줄입니다. 대기열이 길어지면 보간 프레임을 일부 생략합니다.", "Cuts display latency in 60 fps games on a 120 Hz screen. Leaves out some interpolated frames when the queue gets long.")
                : Link.stable() ? t("지연을 줄이려 하지 않고 여유 있는 값으로 고정합니다. 화면이 가끔 걸리면 써 보세요.", "Does not try to cut latency and stays at a safe value. Try it if the picture stutters now and then.") : t("지연을 가능한 만큼 줄이되, 화면이 걸리면 여유를 늘립니다.", "Cuts latency as far as possible and leaves more room when the picture stutters."));

        // lab
        final Options now = Link.options();
        final boolean low = now.lead.equals("low");
        for (Map.Entry<String, Switch> e : lab.entrySet()) Ui.counts(e.getValue(), e.getKey().equals("small") || !now.light && !(low && e.getKey().equals("more")));
        final String off = now.light ? t("화질의 가벼운 처리가 켜져 있어 해상도 줄여 처리만 적용됩니다.", "Light processing is on under Picture, so only Reduced size works.") : low ? t("저지연 모드에서는 30fps 게임을 120fps로 만들지 않습니다.", "In Low latency mode, 30 fps games are not brought to 120 fps.")
                : now.fine && !now.even && Link.chosen("more") ? t("화질의 간격 고르게가 꺼져 있어 30fps 게임을 120fps로 만들지 않습니다.", "Even spacing is off under Picture, so 30 fps games are not brought to 120 fps.") : "";
        Ui.say(labOff, off);
        Ui.show(labOff, !off.isEmpty());
        boolean any = false;
        for (String key : Options.LAB) any |= Link.chosen(key);
        leave.setEnabled(any);
        engine(live && s != null ? s.getString("engine", "") : null);

        // connection
        Ui.say(dropped, (live ? t("연결되어 있습니다.", "Connected.") : recovery == RecoveryStep.BUSY ? t("연결하는 중입니다.", "Connecting.") : t("연결되어 있지 않습니다.", "Not connected.")) + (Link.prefs.contains("droppedAt") ? t(" 마지막 끊김: ", " Last lost: ") + Lang.told(Starter.dropped()) + "." : ""));
        Ui.show(reconnect, !live);
        Ui.say(reconnect, recoveryButton(recovery));
        reconnect.setEnabled(recovery != RecoveryStep.BUSY);
        Ui.show(pcFallback, !live && recovery != RecoveryStep.BUSY);
        for (int i = 0; i < rows.length; ++i) {
            final boolean of = NEEDS[i] != Health.Need.KEY && NEEDS[i] != Health.Need.BATTERY || known;  // both only matter to a registration
            Ui.show(rows[i], of);
            if (of) rows[i].set(Health.of(this, NEEDS[i], live), "!");
        }
        Ui.show(auto, known && !again);
        Ui.show(withdraw, known);
        withdraw.setEnabled(!Starter.busy);
        Ui.show(trust, !known && keyed);
        trust.setEnabled(!Starter.busy);
        Ui.say(rights, String.join("\n\n",
                right(t("보간 프로그램 (adb 권한)", "Interpolation helper (adb rights)"), live, t("화면을 읽고 보간한 화면을 띄웁니다. 이 앱의 요청만 받고, 기기를 끄거나 앱을 지우면 끝납니다. USB 디버깅이 꺼지거나 다시 시작되어도 끝납니다.", "Reads the screen and shows the interpolated picture. It only takes requests from this app and ends when you turn the device off or remove the app. It also ends when USB debugging is turned off or restarts.")),
                right(t("자동 연결용 adb 열쇠", "adb key for automatic connection"), known || keyed, t("adb로 할 수 있는 일을 모두 할 수 있는 강한 열쇠입니다. 이 앱은 정해 둔 몇 가지 명령(설정 변경 권한 받기, 보간 프로그램 시작, 그 기록 읽기)에만 씁니다. 안드로이드 키 저장소에 있어 파일로 꺼낼 수 없습니다.", "A powerful key that can do everything adb can do. This app uses it only for a few fixed commands (getting the permission to change settings, starting the helper, reading its log). It is in the Android Keystore and cannot be taken out as a file.")),
                right(t("시스템 설정 변경", "Change system settings"), Starter.allowed(this), t("자동으로 연결할 때 무선 디버깅을 잠깐 켰다 끄는 데 씁니다.", "Used to turn wireless debugging on and off again when connecting automatically.")),
                right(t("다른 앱 위에 표시", "Show over other apps"), Settings.canDrawOverlays(this), t("프레임 표시창을 손가락으로 옮기는 데 씁니다.", "Used so that you can move the frame rate window with a finger.")),
                right(t("네트워크", "Network"), true, t("이 기기의 adb에 접속하고, '업데이트 확인'이나 '지금 업데이트', '시험 엔진 받기'를 누를 때만 GitHub에서 새 버전을 확인하고 받는 데만 씁니다. 화면이나 정보를 밖으로 보내지 않습니다.", "Used only to connect to adb on this device and, when you press 'Check for updates' or 'Update now', to look up and download a new version from GitHub. Neither the picture nor any information is sent out."))));

        // app
        check.setEnabled(!Update.checking && !Update.busy);
        Ui.say(check, Update.checking ? t("확인하는 중", "Checking") : t("업데이트 확인", "Check for updates"));
        Ui.say(updNow, t("지금 쓰는 버전 ", "Installed version ") + Update.installed(this) + (Update.checking ? "" : Update.checked.equals("same") ? t(". 최신 버전입니다.", ". This is the newest version.")
                : Update.checked.equals("offline") ? t(". 확인하지 못했습니다. 인터넷 연결을 확인하세요.", ". Could not check. Please check the internet connection.") : Update.checked.equals("newer") ? t(". 새 버전이 있습니다. 홈에서 업데이트하세요.", ". There is a new version. Update on the Home page.") : ""));
    }

    /** Not connected: the one thing to do next, first. */
    private void help(RecoveryStep step, boolean again) {
        final Health.Item usb = Health.of(this, Health.Need.USB), wifi = Health.of(this, Health.Need.WIFI);
        switch (step) {
            case BUSY:
                Ui.say(helpTitle, t("연결하는 중", "Connecting"));
                Ui.say(helpHow, Starter.step.isEmpty() ? t("몇 초 걸립니다.", "This takes a few seconds.") : Starter.step);
                break;
            case REGISTER:
                Ui.say(helpTitle, again ? t("다시 등록해야 합니다", "You need to register again") : t("처음 한 번 등록하세요", "Register once"));
                Ui.say(helpHow, again ? t("등록이 풀렸거나 권한이 온전하지 않습니다. 다시 등록하세요.", "The registration is gone or a permission is missing. Register again.") : t("PC 없이 이 기기에서 등록할 수 있습니다. 와이파이가 필요합니다.", "You can register on this device without a PC. Wi-Fi is needed."));
                break;
            case USB:
                Ui.say(helpTitle, t("USB 디버깅을 켜세요", "Turn on USB debugging"));
                Ui.say(helpHow, t("USB 디버깅이 꺼져 있으면 연결이 유지되지 않습니다. 개발자 옵션에서 켜 주세요.", "The connection does not last while USB debugging is off. Turn it on in the developer options."));
                break;
            case WIFI:
                Ui.say(helpTitle, t("와이파이에 연결하세요", "Connect to Wi-Fi"));
                Ui.say(helpHow, Link.auto() ? t("와이파이에 연결되면 앱이 자동 연결을 시도합니다. 와이파이가 없으면 USB로 PC의 설치 도구를 이용하세요.", "The app will try to connect once Wi-Fi is connected. Without Wi-Fi, use the installer on a PC over USB.")
                        : t("와이파이에 연결한 뒤 지금 연결을 누르세요. 와이파이가 없으면 USB로 PC의 설치 도구를 이용하세요.", "Connect to Wi-Fi, then press Connect now. Without Wi-Fi, use the installer on a PC over USB."));
                break;
            default:
                Ui.say(helpTitle, t("다시 연결하기", "Connect again"));
                Ui.say(helpHow, Link.auto() ? t("앱이 자동 연결을 시도합니다. 바로 하려면 아래를 누르세요.", "The app will try to connect by itself. Press below to do it right away.") : t("자동 연결이 꺼져 있습니다. 아래를 눌러 연결하세요.", "Automatic connection is off. Press below to connect."));
                break;
        }
        helpUsb.set(usb, "!");
        helpWifi.set(wifi, "!");
        // The primary action already opens the corresponding settings; show other missing prerequisites only.
        Ui.show(helpUsb, step == RecoveryStep.REGISTER && !usb.ok);
        Ui.show(helpWifi, (step == RecoveryStep.REGISTER || step == RecoveryStep.USB) && !wifi.ok);
        Ui.say(connect, recoveryButton(step));
        Ui.show(connect, step != RecoveryStep.BUSY);
        connect.setEnabled(step != RecoveryStep.BUSY);
        Ui.show(viaPc, step != RecoveryStep.BUSY);
    }

    /** Connected, but it will not last: said before it breaks, because in a game nobody can do anything about it. */
    private void advise(boolean connected, boolean known) {
        final long now = System.currentTimeMillis(), until = known ? Starter.expires(this) : 0;
        final boolean soon = until > 0 && Policy.daysLeft(until, now) <= 3;
        final boolean on = connected && (!known || soon) && now - Link.prefs.getLong("adviceHidden", 0) > Policy.DAY;
        Ui.show(advice, on);
        if (!on) return;
        final Health.Need need = known ? Health.Need.KEY : Health.Need.REGISTERED;
        final Health.Item i = Health.of(this, need);
        Ui.say(adviceTitle, known ? t("등록이 곧 풀립니다", "The registration will expire soon") : t("이 연결은 끊기면 돌아오지 않습니다", "This connection will not come back once lost"));
        Ui.say(adviceHow, known ? i.about : t("기기를 다시 켜거나 USB 상태가 바뀌면 끊길 수 있습니다. 이 기기에 등록해 자동 연결을 켜 두면 와이파이에서 PC 없이 다시 연결할 수 있습니다.", "It can be lost when the device restarts or the USB state changes. If you register on this device and leave automatic connection on, it can connect again over Wi-Fi without a PC."));
        Ui.say(adviceFix, i.button);
        adviceFix.setOnClickListener(v -> Health.fix(this, need));
    }

    private void news() {
        final String v = Update.newest(this);
        Ui.show(fresh, v != null);
        if (v == null) return;
        Ui.say(freshTitle, t("새 버전 ", "New version ") + v);
        final boolean waiting = Update.waiting();
        Ui.say(freshHow, !Update.problem.isEmpty() ? Update.problem : waiting ? t("설치 창에서 업데이트를 누르세요. 창이 안 보이면 아래 버튼으로 다시 엽니다.", "Press Update in the install window. If you cannot see it, open it again with the button below.") : t("GitHub에서 받은 뒤 안드로이드가 설치할지 묻습니다. 설정과 등록은 그대로 남습니다.", "After the download from GitHub, Android asks whether to install it. Settings and registration are kept."));
        Ui.say(update, Update.busy ? t("받는 중", "Downloading") : waiting ? t("설치 창 다시 열기", "Open the install window again") : t("지금 업데이트", "Update now"));
        update.setEnabled(!Update.busy);
    }

    /** The chosen games' own icons say more than a number. */
    private void icons(Set<String> chosen) {
        if (chosen.equals(shown)) return;
        shown = chosen;
        icons.removeAllViews();
        icons.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);  // the button beside them says how many
        int n = 0;
        for (String p : new TreeSet<>(chosen)) {
            if (n >= (wide ? 6 : 4)) break;
            final ImageView v = new ImageView(this);
            try {
                v.setImageDrawable(getPackageManager().getApplicationIcon(p));
            } catch (PackageManager.NameNotFoundException e) {  // uninstalled since
                continue;
            }
            final LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(Ui.dp(this, 36), Ui.dp(this, 36));
            l.rightMargin = Ui.dp(this, 8);
            icons.addView(v, l);
            ++n;
        }
    }

    private static String right(String name, boolean on, String about) {
        return name + ": " + (on ? t("있음", "yes") : t("없음", "no")) + "\n" + about;
    }

    private void say(String a, String b, int color) {
        Ui.say(state, a);
        state.setTextColor(color);
        Ui.say(detail, b);
        Ui.show(detail, !b.isEmpty());
    }
}
