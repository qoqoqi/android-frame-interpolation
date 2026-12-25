package local.fg.control;

import java.util.Map;
import java.util.Set;

/** The class path for the system display library, and the trial in a process of its own: without a device. */
public class ServerJarsTest {
    public static void main(String[] args) throws Exception {
        final String s = ServerJars.SERVICES, nt = ServerJars.NOTHING;
        final Set<String> none = Set.of();
        check(ServerJars.path(null, none::contains).equals(s), "no variable: services.jar alone");
        check(ServerJars.path("", none::contains).equals(s), "an empty variable: services.jar alone");
        check(ServerJars.path("::", none::contains).equals(s), "only separators");

        // Meizu 20, Android 14, as scrcpy issue 4544 shows it
        final String meizu = "/system/framework/com.android.location.provider.jar:" + s + ":/apex/com.android.art/javalib/service-art.jar:/apex/com.flyme.runtime/javalib/service-flyme.jar";
        final Set<String> there = Set.of("/system/framework/com.android.location.provider.jar", s, "/apex/com.android.art/javalib/service-art.jar", "/apex/com.flyme.runtime/javalib/service-flyme.jar");
        check(ServerJars.path(meizu, there::contains).equals(s + ":/system/framework/com.android.location.provider.jar:/apex/com.android.art/javalib/service-art.jar:/apex/com.flyme.runtime/javalib/service-flyme.jar"),
                "services.jar first, the rest in order, once each");
        check(ServerJars.path("relative.jar:/system/framework/gone.jar:/system/framework/notes.txt:" + s, Set.of(s, "/system/framework/notes.txt", "relative.jar")::contains).equals(s),
                "relative, missing and non-jar entries stay out");
        check(ServerJars.path(null, Set.of(nt)::contains).equals(s + ":" + nt), "Nothing's jar without the variable");
        check(ServerJars.path(s + ":" + nt, Set.of(s, nt)::contains).equals(s + ":" + nt), "Nothing's jar once");

        // the trial
        ServerJars.forget();
        check(ServerJars.check(sh("echo '" + ServerJars.OK + "'"), Map.of(), 5000) && ServerJars.note.equals("ok") && ServerJars.known(), "a trial that loads");
        check(ServerJars.check(sh("exit 3"), Map.of(), 5000), "the first answer stays");

        ServerJars.forget();
        check(!ServerJars.check(sh("echo \"Native registration unable to find class 'com/android/server/DeviceControlService'; aborting...\"; kill -ABRT $$"), Map.of(), 5000)
                && ServerJars.note.contains("DeviceControlService") && !ServerJars.known(), "a trial that the library ends: " + ServerJars.note);

        ServerJars.forget();
        long t = System.nanoTime();
        check(!ServerJars.check(sh("sleep 30"), Map.of(), 500) && ServerJars.note.startsWith("no answer") && System.nanoTime() - t < 3e9, "a trial that hangs is ended: " + ServerJars.note);

        ServerJars.forget();
        check(!ServerJars.check(new String[]{"/no/such/app_process"}, Map.of(), 5000) && ServerJars.note.startsWith("could not try"), "no program to try with");

        ServerJars.forget();
        check(!ServerJars.check(sh("echo something else; exit 0"), Map.of(), 5000), "a clean end without the word does not count");

        ServerJars.forget();
        check(!ServerJars.check(sh("test \"$FG_X\" = 1 && echo '" + ServerJars.OK + "'"), Map.of("FG_X", "2"), 5000)
                && ServerJars.check(sh("echo never"), Map.of(), 5000) == false, "the environment reaches it");
        ServerJars.forget();
        check(ServerJars.check(sh("test \"$FG_X\" = 1 && echo '" + ServerJars.OK + "'"), Map.of("FG_X", "1"), 5000), "the environment reaches it, 2");

        // the real trial on a JVM, where there is no such library: it must say no, not hang or crash this process
        ServerJars.forget();
        final String java = System.getProperty("java.home") + "/bin/java";
        check(!ServerJars.check(new String[]{java, "-cp", System.getProperty("java.class.path"), "local.fg.control.ServerJars"}, Map.of("SYSTEMSERVERCLASSPATH", meizu), 20000)
                && ServerJars.note.contains("ClassNotFoundException"), "the real main without Android: " + ServerJars.note);
        System.out.println("server jars ok");
    }

    static String[] sh(String script) {
        return new String[]{"/bin/sh", "-c", script};
    }

    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }
}
