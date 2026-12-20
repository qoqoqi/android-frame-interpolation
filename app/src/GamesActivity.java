package local.fg.control;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.CheckedTextView;
import android.widget.LinearLayout;
import android.widget.ListView;

import java.text.Collator;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.TreeMap;

/** Pick the apps in which interpolation turns on by itself. */
public class GamesActivity extends Activity {
    private static final class App {
        String pkg, name;
        Drawable icon;  // loaded when the row is first shown, not for every launcher app up front
    }

    private final List<App> apps = new ArrayList<>();
    private Set<String> chosen;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        Ui.window(this);
        chosen = Link.games();
        PackageManager pm = getPackageManager();
        TreeMap<String, App> all = new TreeMap<>();
        for (ResolveInfo r : pm.queryIntentActivities(new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0)) {
            App a = new App();
            a.pkg = r.activityInfo.packageName;
            if (a.pkg.equals(getPackageName()) || all.containsKey(a.pkg)) continue;
            a.name = r.activityInfo.applicationInfo.loadLabel(pm).toString();
            all.put(a.pkg, a);
        }
        apps.addAll(all.values());
        final Collator c = Collator.getInstance(Locale.KOREAN);
        final Set<String> first = Link.games();  // the order stays while the screen is open
        apps.sort((x, y) -> first.contains(x.pkg) != first.contains(y.pkg) ? (first.contains(x.pkg) ? -1 : 1) : c.compare(x.name, y.name));

        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setFitsSystemWindows(true);
        View t = Ui.text(this, "보간을 켤 게임", 20, Ui.TEXT);
        final int p = Ui.dp(col, 20);
        t.setPadding(p, p, p, p / 2);
        col.addView(t);
        ListView list = new ListView(this);
        list.setDividerHeight(0);
        list.setAdapter(new Rows());
        list.setOnItemClickListener((l, v, i, id) -> {
            final String k = apps.get(i).pkg;
            if (!chosen.remove(k)) chosen.add(k);
            ((CheckedTextView) v).setChecked(chosen.contains(k));
            Link.games(chosen);
        });
        col.addView(list, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        setContentView(col);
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
            v.setText(a.name);
            v.setChecked(chosen.contains(a.pkg));
            return v;
        }
    }
}
