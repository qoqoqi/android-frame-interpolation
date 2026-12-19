package local.fg.control;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Shared looks: dark, because it is opened between games. */
final class Ui {
    static final int BG = 0xFF0E1514, CARD = 0xFF18211F, TEXT = 0xFFE6EDEB, DIM = 0xFF9DB0AC, ACCENT = 0xFF4DD0C4, WARN = 0xFFFFB86B;

    static int dp(View v, float d) {
        return Math.round(d * v.getResources().getDisplayMetrics().density);
    }

    static TextView text(Activity a, String s, float sp, int color) {
        TextView t = new TextView(a);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(color);
        t.setLineSpacing(0, 1.15f);
        return t;
    }

    static TextView title(Activity a, String s) {
        TextView t = text(a, s, 15, DIM);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setAccessibilityHeading(true);
        return t;
    }

    static LinearLayout card(Activity a, LinearLayout into) {
        LinearLayout c = new LinearLayout(a);
        c.setOrientation(LinearLayout.VERTICAL);
        GradientDrawable g = new GradientDrawable();
        g.setColor(CARD);
        g.setCornerRadius(dp(into, 14));
        c.setBackground(g);
        final int p = dp(into, 18);
        c.setPadding(p, p, p, p);
        LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        l.topMargin = dp(into, 12);
        into.addView(c, l);
        return c;
    }

    /** A heading that opens and closes a body below it (closed to begin with). Returns the body; add its views there. */
    static LinearLayout fold(Activity a, LinearLayout into, String title) {
        final TextView head = text(a, "\u25B8 " + title, 15, ACCENT);
        head.setTypeface(Typeface.DEFAULT_BOLD);
        head.setMinHeight(dp(into, 40));
        head.setGravity(android.view.Gravity.CENTER_VERTICAL);
        head.setClickable(true);
        head.setContentDescription(title);
        final LinearLayout body = new LinearLayout(a);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setVisibility(View.GONE);
        head.setOnClickListener(v -> {
            final boolean open = body.getVisibility() != View.VISIBLE;
            body.setVisibility(open ? View.VISIBLE : View.GONE);
            head.setText((open ? "\u25BE " : "\u25B8 ") + title);
        });
        into.addView(head, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        into.addView(body, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return body;
    }

    /** Space above a view that is already in a LinearLayout. */
    static void gap(View v, float d) {
        ((LinearLayout.LayoutParams) v.getLayoutParams()).topMargin = dp(v, d);
    }

    static ColorStateList tint() {
        return new ColorStateList(new int[][]{{android.R.attr.state_checked}, {}}, new int[]{ACCENT, DIM});
    }

    static void window(Activity a) {
        a.getWindow().setStatusBarColor(BG);
        a.getWindow().setNavigationBarColor(BG);
        a.getWindow().getDecorView().setBackgroundColor(BG);
    }

    private Ui() {
    }
}
