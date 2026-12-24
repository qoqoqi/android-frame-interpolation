package local.fg.control;

import static local.fg.control.Lang.t;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.Switch;
import android.widget.TextView;

/**
 * Shared looks. Dark, because it is opened between games. White stands for the game's own frames and teal for the ones
 * the app adds, as in the icon, so teal is kept for "interpolating" and for the one thing to press next.
 * Everything that can be pressed is 48 dp high at least and shows a ring when a gamepad's buttons move onto it.
 */
final class Ui {
    static final int BG = 0xFF0E1514, RAIL = 0xFF131C1A, CARD = 0xFF1B2624, FIELD = 0xFF263431, LINE = 0xFF2A3835,
            TEXT = 0xFFE6EDEB, DIM = 0xFF9DB0AC, ACCENT = 0xFF4DD0C4, ON_ACCENT = 0xFF06211E, WARN = 0xFFFFB86B;

    static int dp(View v, float d) {
        return dp(v.getContext(), d);
    }

    static int dp(Context c, float d) {
        return Math.round(d * c.getResources().getDisplayMetrics().density);
    }

    static TextView text(Context a, String s, float sp, int color) {
        TextView t = new TextView(a);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(color);
        t.setLineSpacing(0, 1.15f);
        return t;
    }

    static TextView bold(Context a, String s, float sp, int color) {
        final TextView t = text(a, s, sp, color);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    /** The name of a page. */
    static TextView heading(Context a, LinearLayout into, String s) {
        final TextView t = bold(a, s, 22, TEXT);
        t.setAccessibilityHeading(true);
        into.addView(t);
        return t;
    }

    /** The name of a group on a page, with a line above it that sets it off from the one before. */
    static TextView section(Context a, LinearLayout into, String s) {
        final View line = new View(a);
        line.setBackgroundColor(LINE);
        final LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Math.max(1, dp(a, 1)));
        l.topMargin = dp(a, 20);
        into.addView(line, l);
        final TextView t = bold(a, s, 16, TEXT);
        t.setAccessibilityHeading(true);
        into.addView(t);
        gap(t, 16);
        return t;
    }

    static TextView note(Context a, LinearLayout into, String s, float above) {
        final TextView t = text(a, s, 14, DIM);
        into.addView(t);
        gap(t, above);
        return t;
    }

    /** Things side by side, each as high as it is: with the texts on one line, as is the default, the lower ones are cut off. */
    static LinearLayout line(Context a) {
        final LinearLayout c = new LinearLayout(a);
        c.setBaselineAligned(false);
        c.setGravity(Gravity.CENTER_VERTICAL);
        return c;
    }

    static LinearLayout column(Context a) {
        final LinearLayout c = new LinearLayout(a);
        c.setOrientation(LinearLayout.VERTICAL);
        return c;
    }

    /** A filled panel, only for what needs the user now. */
    static LinearLayout panel(Context a, LinearLayout into) {
        final LinearLayout c = column(a);
        c.setBackground(shape(a, CARD, 12, 0));
        final int p = dp(a, 18);
        c.setPadding(p, dp(a, 16), p, p);
        final LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        l.topMargin = dp(a, 14);
        into.addView(c, l);
        return c;
    }

    private static GradientDrawable shape(Context a, int color, float radius, int ring) {
        final GradientDrawable g = new GradientDrawable();
        g.setColor(color);
        g.setCornerRadius(dp(a, radius));
        if (ring != 0) g.setStroke(dp(a, 2), ring);
        return g;
    }

    /** A background that shows presses, and a ring while a gamepad or keyboard is on it. `on`: the colour while selected or checked. */
    static Drawable press(Context a, int color, int on, float radius) {
        final StateListDrawable s = new StateListDrawable();
        final int ring = color == ACCENT ? TEXT : ACCENT;
        s.addState(new int[]{android.R.attr.state_focused, android.R.attr.state_checked}, shape(a, on, radius, ACCENT));
        s.addState(new int[]{android.R.attr.state_focused, android.R.attr.state_selected}, shape(a, on, radius, ACCENT));
        s.addState(new int[]{android.R.attr.state_focused}, shape(a, color, radius, ring));
        s.addState(new int[]{android.R.attr.state_checked}, shape(a, on, radius, 0));
        s.addState(new int[]{android.R.attr.state_selected}, shape(a, on, radius, 0));
        s.addState(new int[]{}, shape(a, color, radius, 0));
        return new RippleDrawable(ColorStateList.valueOf(0x33FFFFFF), s, shape(a, 0xFFFFFFFF, radius, 0));
    }

    static Button button(Context a, LinearLayout into, String s, boolean primary) {
        final Button b = new Button(a);
        b.setText(s);
        b.setAllCaps(false);
        b.setTextSize(16);
        b.setMinHeight(dp(a, 48));
        b.setMinimumHeight(dp(a, 48));
        b.setMinWidth(dp(a, 120));
        b.setPadding(dp(a, 20), dp(a, 8), dp(a, 20), dp(a, 8));
        b.setStateListAnimator(null);
        b.setElevation(0);
        look(b, primary);
        final LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        l.topMargin = into.getOrientation() == LinearLayout.VERTICAL ? dp(a, 12) : 0;  // in a line, the line has the space above
        into.addView(b, l);
        return b;
    }

    static void look(Button b, boolean primary) {
        b.setTypeface(primary ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
        b.setTextColor(new ColorStateList(new int[][]{{-android.R.attr.state_enabled}, {}}, new int[]{primary ? 0xFF2A5F59 : 0xFF6C7D79, primary ? ON_ACCENT : TEXT}));
        b.setBackground(press(b.getContext(), primary ? ACCENT : FIELD, FIELD, 10));
    }

    /** A switch with its explanation as one thing to press and to read out. */
    static Switch toggle(Context a, LinearLayout into, String name, String about, boolean on) {
        final Switch w = new Switch(a);
        w.setText(two(name, about));
        w.setTextSize(16);
        w.setTextColor(TEXT);
        w.setLineSpacing(0, 1.12f);
        w.setGravity(Gravity.CENTER_VERTICAL);
        w.setMinHeight(dp(a, 56));
        w.setSwitchPadding(dp(a, 20));
        w.setPadding(dp(a, 8), dp(a, 8), dp(a, 8), dp(a, 8));
        w.setBackground(press(a, 0, 0, 10));
        w.setThumbTintList(tint());
        w.setChecked(on);
        into.addView(w, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        side(w, -8);
        return w;
    }

    /** Whether a choice counts at the moment. The system only darkens the switch a little, which looks the same as one that is on. */
    static void counts(View v, boolean on) {
        v.setEnabled(on);
        v.setAlpha(on ? 1 : .45f);
    }

    static CharSequence two(String name, String about) {
        if (about.isEmpty()) return name;
        final SpannableString s = new SpannableString(name + "\n" + about);
        s.setSpan(new RelativeSizeSpan(.85f), name.length() + 1, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        s.setSpan(new ForegroundColorSpan(DIM), name.length() + 1, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        return s;
    }

    /** One of a few, side by side. The ids are `first`, `first` + 1 and so on, in the given order. */
    static RadioGroup choice(Context a, LinearLayout into, int first, String... names) {
        final RadioGroup g = new RadioGroup(a);
        g.setOrientation(LinearLayout.HORIZONTAL);
        g.setBackground(shape(a, CARD, 12, 0));
        final int p = dp(a, 4);
        g.setPadding(p, p, p, p);
        for (int i = 0; i < names.length; ++i) {
            final RadioButton r = new RadioButton(a);
            r.setId(first + i);
            r.setText(names[i]);
            r.setButtonDrawable(null);
            r.setGravity(Gravity.CENTER);
            r.setTextSize(16);
            r.setMinHeight(dp(a, 48));
            r.setPadding(p, p, p, p);
            r.setTextColor(new ColorStateList(new int[][]{{android.R.attr.state_checked}, {}}, new int[]{ON_ACCENT, TEXT}));
            r.setBackground(press(a, 0, TEXT, 9));  // not teal: "off" can be the chosen one
            g.addView(r, new RadioGroup.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1));
        }
        final LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        l.topMargin = dp(a, 12);
        into.addView(g, l);
        return g;
    }

    /** A line that opens and closes a body below it (closed to begin with). Returns the body; add its views there. */
    static LinearLayout fold(Context a, LinearLayout into, String title) {
        final Button head = button(a, into, "\u25B8  " + title, false);
        head.setContentDescription(title);
        head.setStateDescription(t("접힘", "closed"));
        final LinearLayout body = column(a);
        body.setVisibility(View.GONE);
        head.setOnClickListener(v -> {
            final boolean open = body.getVisibility() != View.VISIBLE;
            body.setVisibility(open ? View.VISIBLE : View.GONE);
            head.setText((open ? "\u25BE  " : "\u25B8  ") + title);
            head.setStateDescription(open ? t("펼쳐짐", "open") : t("접힘", "closed"));
        });
        into.addView(body, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return body;
    }

    /** Space above a view that is already in a LinearLayout. */
    static void gap(View v, float d) {
        ((LinearLayout.LayoutParams) v.getLayoutParams()).topMargin = dp(v, d);
    }

    private static void side(View v, float d) {
        final LinearLayout.LayoutParams l = (LinearLayout.LayoutParams) v.getLayoutParams();
        l.leftMargin = l.rightMargin = dp(v, d);
    }

    static void show(View v, boolean on) {
        final int want = on ? View.VISIBLE : View.GONE;
        if (v.getVisibility() != want) v.setVisibility(want);
    }

    /** Only when it changed: the screens are refreshed every second, and setting the same text again makes a screen reader start over. */
    static void say(TextView t, CharSequence s) {
        if (!s.toString().contentEquals(t.getText())) t.setText(s);
    }

    static ColorStateList tint() {
        return new ColorStateList(new int[][]{{android.R.attr.state_checked}, {}}, new int[]{ACCENT, DIM});
    }

    static void window(Activity a) {
        a.getWindow().setStatusBarColor(BG);
        a.getWindow().setNavigationBarColor(BG);
        a.getWindow().getDecorView().setBackgroundColor(BG);
    }

    static boolean wide(Context c) {
        return c.getResources().getConfiguration().screenWidthDp >= 600;
    }

    /** One line of the connection: a mark, what it is, how it stands, and a button while something is to be done. */
    static final class Row extends LinearLayout {
        private final TextView mark, words;
        private final Button fix;
        private String was = "";

        /** `roomy`: there is width for the button beside the words; it goes below them otherwise. */
        Row(Activity a, LinearLayout into, Health.Need need, String number, boolean roomy) {
            super(a);
            setOrientation(HORIZONTAL);
            setBaselineAligned(false);
            setGravity(roomy ? Gravity.CENTER_VERTICAL : Gravity.TOP);
            setMinimumHeight(dp(a, 56));
            mark = bold(a, number, 15, DIM);
            mark.setGravity(Gravity.CENTER);
            mark.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
            addView(mark, new LayoutParams(dp(a, 28), dp(a, 28)));
            if (!roomy) gap(mark, 10);
            words = text(a, "", 16, TEXT);
            final LayoutParams w = new LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
            w.leftMargin = dp(a, 14);
            w.topMargin = w.bottomMargin = dp(a, 8);
            if (roomy) {
                addView(words, w);
                fix = button(a, this, "", false);
                gap(fix, 0);
                ((LayoutParams) fix.getLayoutParams()).leftMargin = dp(a, 12);
            } else {
                final LinearLayout both = column(a);
                addView(both, w);
                both.addView(words);
                fix = button(a, both, "", false);
                gap(fix, 6);
            }
            fix.setOnClickListener(v -> Health.fix(a, need));
            into.addView(this, new LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }

        void set(Health.Item i, String number) {
            final String now = i.ok + i.name + i.about + i.button + number;
            if (now.equals(was)) return;
            was = now;
            words.setText(two(i.name, i.about));
            words.setContentDescription(i.name + ", " + (i.ok ? t("됨", "done") : t("확인 필요", "needs attention")) + ". " + i.about);
            mark.setText(i.ok ? "\u2713" : number);
            mark.setTextColor(i.ok ? ON_ACCENT : number.equals("!") ? ON_ACCENT : TEXT);
            mark.setBackground(shape(getContext(), i.ok ? ACCENT : number.equals("!") ? WARN : FIELD, 14, 0));
            fix.setText(i.button);
            fix.setContentDescription(i.name + ": " + i.button);
            show(fix, !i.ok);
        }
    }

    /**
     * The picture of what the app does, and of whether it is doing it: the game's frames in white, and between them the
     * added ones, filled in while they are being added and hollow while they are not.
     */
    static final class Frames extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private float fill;
        private boolean on, linked;

        Frames(Context c) {
            super(c);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);  // the words below say it
        }

        void set(boolean linked, boolean on) {
            if (this.linked == linked && this.on == on) return;
            this.linked = linked;
            this.on = on;
            final ValueAnimator a = ValueAnimator.ofFloat(fill, on ? 1 : 0).setDuration(500);  // stays at the end value at once when the user has animations off
            a.addUpdateListener(v -> {
                fill = (float) v.getAnimatedValue();
                invalidate();
            });
            a.start();
        }

        @Override
        protected void onDraw(Canvas c) {
            final int n = 7;
            final float gap = dp(this, 5), w = (getWidth() - gap * (n - 1)) / n, h = getHeight(), r = dp(this, 2), line = dp(this, 1.5f);
            for (int i = 0; i < n; ++i) {
                final float x = i * (w + gap);
                if (i % 2 == 0) {
                    p.setStyle(Paint.Style.FILL);
                    p.setColor(linked ? TEXT : 0xFF5B6B67);
                    c.drawRoundRect(x, 0, x + w, h, r, r, p);
                } else {
                    p.setStyle(Paint.Style.STROKE);
                    p.setStrokeWidth(line);
                    p.setColor(linked ? ACCENT : 0xFF3A4946);
                    c.drawRoundRect(x + line / 2, line / 2, x + w - line / 2, h - line / 2, r, r, p);
                    final float part = Math.max(0, Math.min(1, fill * 3 - i / 2));  // one after the other
                    if (part > 0) {
                        p.setStyle(Paint.Style.FILL);
                        c.drawRoundRect(x, h * (1 - part), x + w, h, r, r, p);
                    }
                }
            }
        }
    }

    private Ui() {
    }
}
