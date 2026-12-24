package local.fg.control;

import static local.fg.control.Lang.t;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.Button;
import android.widget.CheckedTextView;
import android.widget.LinearLayout;
import android.widget.ListView;

import java.text.Collator;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.TreeMap;

/** Pick the apps in which interpolation turns on by itself, and which of them get BFI (black frames) instead. */
public class GamesActivity extends Activity {
    private static final class App {
        String pkg, name;
        boolean game;  // what its maker says it is
        Drawable icon;  // loaded when the row is first shown, not for every launcher app up front
    }

    private final List<App> apps = new ArrayList<>();
    private Set<String> chosen, bfi;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        Ui.window(this);
        chosen = Link.games();
        bfi = Link.bfiGames();
        PackageManager pm = getPackageManager();
        TreeMap<String, App> all = new TreeMap<>();
        for (ResolveInfo r : pm.queryIntentActivities(new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0)) {
            App a = new App();
            a.pkg = r.activityInfo.packageName;
            if (a.pkg.equals(getPackageName()) || all.containsKey(a.pkg)) continue;
            a.name = r.activityInfo.applicationInfo.loadLabel(pm).toString();
            a.game = r.activityInfo.applicationInfo.category == ApplicationInfo.CATEGORY_GAME;
            all.put(a.pkg, a);
        }
        apps.addAll(all.values());
        final Collator c = Collator.getInstance(Locale.KOREAN);
        final Set<String> first = Link.games();  // the order stays while the screen is open
        apps.sort((x, y) -> first.contains(x.pkg) != first.contains(y.pkg) ? (first.contains(x.pkg) ? -1 : 1) : x.game != y.game ? (x.game ? -1 : 1) : c.compare(x.name, y.name));

        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setFitsSystemWindows(true);
        final int p = Ui.dp(col, 20);
        final LinearLayout top = Ui.line(this);
        top.setPadding(p, p / 2, p, p / 2);
        final LinearLayout words = Ui.column(this);
        Ui.heading(this, words, t("보간을 켤 게임", "Games to interpolate"));
        Ui.note(this, words, t("눌러서 보간, BFI(검은 프레임), 끄기를 바꿉니다. BFI는 60fps 게임에서만 작동하고 화면이 깜빡이니, 빛에 민감하면 쓰지 마세요. 고른 앱과 게임이 위에 있습니다. 에뮬레이터 게임은 에뮬레이터 앱을 고르세요.", "Tap to switch between interpolation, BFI (black frames) and off. BFI works only in 60 fps games and makes the screen flicker; do not use it if you are sensitive to flashing light. Chosen apps and games are at the top. For emulated games, choose the emulator app."), 2);
        top.addView(words, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        final Button done = Ui.button(this, top, t("완료", "Done"), true);
        ((LinearLayout.LayoutParams) done.getLayoutParams()).leftMargin = p;
        Ui.gap(done, 0);
        done.setOnClickListener(v -> finish());
        col.addView(top);
        ListView list = new ListView(this);
        list.setDividerHeight(0);
        list.setAdapter(new Rows());
        list.setOnItemClickListener((l, v, i, id) -> {
            final String k = apps.get(i).pkg;
            if (!chosen.contains(k)) chosen.add(k);          // off -> interpolation
            else if (!bfi.remove(k)) bfi.add(k);             // interpolation -> BFI
            else chosen.remove(k);                           // BFI -> off
            ((CheckedTextView) v).setChecked(chosen.contains(k));
            ((CheckedTextView) v).setText(label(apps.get(i)));
            Link.games(chosen);
            Link.bfiGames(bfi);
        });
        col.addView(list, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        setContentView(col);
    }

    private CharSequence label(App a) {
        final String how = !chosen.contains(a.pkg) ? "" : bfi.contains(a.pkg) ? "BFI" : t("보간", "Interpolation");
        return Ui.two(a.name, how.isEmpty() ? a.game ? t("게임", "Game") : "" : a.game ? how + " · " + t("게임", "Game") : how);
    }

    private final class Rows extends BaseAdapter {
        @Override public int getCount() { return apps.size(); }
        @Override public Object getItem(int i) { return apps.get(i); }
        @Override public long getItemId(int i) { return i; }

        @Override
        public View getView(int i, View old, ViewGroup into) {
            CheckedTextView v = old != null ? (CheckedTextView) old : (CheckedTextView) getLayoutInflater().inflate(android.R.layout.simple_list_item_multiple_choice, into, false);
            final App a = apps.get(i);
            if (a.icon == null) {
                try {
                    a.icon = getPackageManager().getApplicationIcon(a.pkg);
                } catch (PackageManager.NameNotFoundException e) {  // uninstalled while the list is open
                    a.icon = getPackageManager().getDefaultActivityIcon();
                }
            }
            final int s = Ui.dp(v, 36), p = Ui.dp(v, 20);
            a.icon.setBounds(0, 0, s, s);
            v.setCompoundDrawablesRelative(a.icon, null, null, null);
            v.setCompoundDrawablePadding(Ui.dp(v, 14));
            v.setPadding(p, 0, p, 0);
            v.setMinHeight(Ui.dp(v, 56));
            v.setTextColor(Ui.TEXT);
            v.setTextSize(16);
            v.setCheckMarkTintList(Ui.tint());
            v.setText(label(a));
            v.setChecked(chosen.contains(a.pkg));
            return v;
        }
    }
}
