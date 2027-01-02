package local.fg.control;

import android.system.Os;

import java.io.File;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/**
 * Where the interpolation process starts, in the app's own engine and in a trial one (Pack) alike:
 *   CLASSPATH=<apk or engine.zip> app_process / local.fg.control.Engine <dir> <width> <height>
 * The broker only passes on what the user chose from the list of this engine (FG_CHOSEN) and how large the screen is. What that means, at which size it
 * works and which settings Live gets, is decided here, so that an engine brings its own rules. docs/ENGINE_PACK.md has the contract.
 */
public final class Engine {
    public static void main(String[] a) throws Throwable {
        final File dir = new File(a[0]);
        final String chosen = System.getenv("FG_CHOSEN");
        final Set<String> on = new HashSet<>(Arrays.asList((chosen == null ? "" : chosen).split(" ")));
        String lead = "auto", more = "0";
        for (String w : on) {
            if (w.startsWith("lead=")) lead = w.substring(5);
            else if (w.startsWith("more=")) more = w.substring(5);
            else if (w.matches("FG_[A-Z0-9_]+")) Os.setenv(w, "1", true);  // a switch of a trial engine that Live reads itself (docs/FLAGS.md)
        }
        final Options o = new Options(lead, more, on::contains);
        int[] at = o.size(Integer.parseInt(a[1]), Integer.parseInt(a[2]));
        if (System.getenv("FG_TAP") != null) {  // the app's own pictures: always at their size, which the broker knows from a try before
            final String s = System.getenv("FG_TAP_SIZE");
            at = s == null ? new int[]{Integer.parseInt(a[1]), Integer.parseInt(a[2])} : Arrays.stream(s.split("x")).mapToInt(Integer::parseInt).toArray();
        }
        Files.write(new File(dir, "plan.bin").toPath(), o.plan(at[0], at[1]));
        if (System.getenv("FG_NPU") != null && !o.goal.isEmpty()) {  // it makes one picture between two, no more; the sizes are for Live to judge
            System.out.println("tell npu goal");
            Os.unsetenv("FG_NPU");
        }
        for (Map.Entry<String, String> e : o.environment().entrySet()) Os.setenv(e.getKey(), e.getValue(), true);  // for System.getenv(name) here and getenv() in liblive.so
        try {
            Class.forName("Live").getMethod("main", String[].class).invoke(null, (Object) new String[]{a[0], "1e8", o.lead.equals("low") ? "auto" : o.lead, "interp-watch"});
        } catch (java.lang.reflect.InvocationTargetException e) {
            throw e.getCause();
        }
    }

    private Engine() {
    }
}
