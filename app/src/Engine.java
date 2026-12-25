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
 * The broker only says what the user chose (FG_CHOSEN, FG_LEAD) and how large the screen is. What that means, which plans it
 * takes and which settings Live gets, is decided here, so that an engine brings its own rules. docs/ENGINE_PACK.md has the contract.
 */
public final class Engine {
    public static void main(String[] a) throws Throwable {
        final File dir = new File(a[0]);
        final String chosen = System.getenv("FG_CHOSEN");
        final Set<String> on = new HashSet<>(Arrays.asList((chosen == null ? "" : chosen).split(" ")));
        final Options o = new Options(System.getenv("FG_LEAD"), on::contains);
        final int[] at = o.size(Integer.parseInt(a[1]), Integer.parseInt(a[2]));
        Files.write(new File(dir, "plan.bin").toPath(), o.plan(at[0], at[1]));
        // with both, the interpolation changes to the light one by itself while the normal one is too much
        final File other = new File(dir, "light.bin");
        if (o.eases()) Files.write(other.toPath(), Plan.build(at[0], at[1], true));
        else Files.deleteIfExists(other.toPath());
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
