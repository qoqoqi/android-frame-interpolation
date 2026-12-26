package local.fg.control;

import java.io.BufferedReader;
import java.io.File;
import java.io.InputStreamReader;
import java.lang.reflect.Method;
import java.util.LinkedHashSet;
import java.util.Map;
import java.util.concurrent.TimeUnit;
import java.util.function.Predicate;

/**
 * Since Android 14, DisplayControl is in services.jar, and its native half (libandroid_servers) registers the methods of
 * every class it knows as it loads and ends the process for one it cannot find. Some makers keep such classes in jars of
 * their own: Nothing (NtResourceDetector, our feedback), Meizu, Honor and Tecno (scrcpy issues 4544, 4823 and 5274). So
 * the loader gets the system server's own class path, services.jar first. And because no catch can stop that end, a
 * process of its own tries it first: where it dies, nothing loads the library, and its users do without it (Broker: the
 * refresh rate; Live: a mirror through DisplayManager). No Android classes but by reflection, so that tools/test.sh can
 * run it.
 */
public final class ServerJars {
    static final String SERVICES = "/system/framework/services.jar", NOTHING = "/system/framework/nt-services.jar";
    private static final String SHARED = "local.fg.DisplayControl";
    static final String OK = "system display library loads";

    private static volatile Boolean usable;
    static volatile String note = "";

    /** The loader's class path: services.jar, then whatever of `env` (SYSTEMSERVERCLASSPATH) is a jar that is there. */
    static String path(String env, Predicate<String> isFile) {
        final LinkedHashSet<String> jars = new LinkedHashSet<>();
        jars.add(SERVICES);  // first, so that a class found before is found where it was
        if (env != null) for (String j : env.split(":")) if (j.startsWith("/") && j.endsWith(".jar") && isFile.test(j)) jars.add(j);
        if (isFile.test(NOTHING)) jars.add(NOTHING);  // in case a Nothing phone leaves it out of the variable
        return String.join(File.pathSeparator, jars);
    }

    /** DisplayControl, its native methods registered. Where the library cannot register itself, this ends the process. */
    public static Class<?> load() throws Throwable {
        // A process takes a native library only once, and the broker may hold two engines, one after the other.
        final Object had = System.getProperties().get(SHARED);
        if (had instanceof Class) return (Class<?>) had;
        final ClassLoader cl = (ClassLoader) Class.forName("com.android.internal.os.ClassLoaderFactory")
                .getMethod("createClassLoader", String.class, String.class, String.class, ClassLoader.class, int.class, boolean.class, String.class)
                .invoke(null, path(System.getenv("SYSTEMSERVERCLASSPATH"), j -> new File(j).isFile()), null, null, ClassLoader.getSystemClassLoader(), 0, true, null);
        final Class<?> control = cl.loadClass("com.android.server.display.DisplayControl");
        final Method lib = Runtime.class.getDeclaredMethod("loadLibrary0", Class.class, String.class);
        lib.setAccessible(true);
        lib.invoke(Runtime.getRuntime(), control, "android_servers");
        System.getProperties().put(SHARED, control);
        return control;
    }

    /** For the tests: try again. */
    static synchronized void forget() {
        usable = null;
        note = "";
    }

    /** What the trial found, or null before it ended. */
    public static Boolean known() {
        return usable;
    }

    /**
     * Whether `load` lives through it here, tried once: `command` runs this class's main with `env`. Waits up to `ms`; a trial
     * that takes longer counts as a no. The first answer stays for the life of this process.
     */
    static synchronized boolean check(String[] command, Map<String, String> env, long ms) {
        if (usable != null) return usable;
        final StringBuilder out = new StringBuilder();
        boolean ok = false;
        String why;
        try {
            final ProcessBuilder b = new ProcessBuilder(command).redirectErrorStream(true);
            b.environment().putAll(env);
            final Process p = b.start();
            p.getOutputStream().close();
            final Thread read = new Thread(() -> {
                try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                    for (String l; (l = r.readLine()) != null; ) synchronized (out) {
                        if (out.length() < 2000) out.append(l).append('\n');
                    }
                } catch (Exception ignored) {  // ended
                }
            });
            read.setDaemon(true);
            read.start();
            if (!p.waitFor(ms, TimeUnit.MILLISECONDS)) {
                p.destroyForcibly();
                why = "no answer in " + ms / 1000.0 + " s";
            } else {
                read.join(1000);
                final String said;
                synchronized (out) {
                    said = out.toString();
                }
                ok = p.exitValue() == 0 && said.contains(OK);
                why = ok ? "ok" : "ended with " + p.exitValue() + ": " + last(said);
            }
        } catch (Exception e) {
            why = "could not try: " + e;
        }
        note = why;
        usable = ok;
        return ok;
    }

    private static String last(String s) {
        final String[] lines = s.trim().split("\n");
        for (int i = lines.length - 1; i >= 0; --i) {  // the last line that is not a stack frame
            final String l = lines[i].trim();
            if (!l.isEmpty() && !l.startsWith("at ") && !l.startsWith("...")) return l;
        }
        return "(nothing said)";
    }

    // The trial: CLASSPATH=<engine.zip> app_process / local.fg.control.ServerJars
    public static void main(String[] a) throws Throwable {
        load();
        System.out.println(OK);
        System.exit(0);
    }
}
