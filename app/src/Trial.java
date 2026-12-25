package local.fg.control;

import static local.fg.control.Lang.t;

import android.content.Context;
import android.content.pm.PackageManager;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

/** The trial engine the user put in, on the app's side: one file, kept until the user takes it out, it keeps stopping, or a newer app arrives. */
final class Trial {
    /** One pre-release that always holds the engine to try now; "latest" never points to it. */
    static final String FROM = Update.RELEASES + "download/engine/engine.fge";
    static volatile Pack pack;
    private static volatile Choices own;  // of the engine in the app
    static volatile String problem = "";
    static volatile boolean busy;

    private static File file(Context c) {
        return new File(c.getFilesDir(), "engine.fge");
    }

    private static Pack open(Context c, byte[] b) throws IOException {
        final Pack p;
        try (InputStream in = c.getAssets().open("engine.cer")) {
            p = Pack.open(b, Pack.key(in));
        }
        if (p.app < code(c)) throw new IOException(t("앱에 든 엔진이 더 새것이라 쓰지 않습니다.", "Not used: the engine in the app is newer."));
        return p;
    }

    private static long code(Context c) {
        try {
            return c.getPackageManager().getPackageInfo(Broker.PKG, 0).getLongVersionCode();
        } catch (PackageManager.NameNotFoundException e) {  // it is this app
            throw new IllegalStateException(e);
        }
    }

    /** What was put in before this process started. Not on the main thread. */
    static synchronized void load(Context c) {
        if (pack != null || !file(c).exists()) return;
        try {
            pack = open(c, Files.readAllBytes(file(c).toPath()));
        } catch (IOException e) {  // an update of the app has overtaken it, as a rule
            problem = e.getMessage();
            file(c).delete();
        }
    }

    /** From the button: the engine to try now. Not on the main thread. */
    static void fetch(Context c) {
        take(c, () -> {
            final HttpURLConnection h = Update.open(FROM);
            try {
                if (h.getResponseCode() == 404) throw new IOException(t("지금 올라와 있는 시험 엔진이 없습니다.", "There is no trial engine at the moment."));
                if (h.getResponseCode() != 200) throw new IOException(t("응답 ", "response ") + h.getResponseCode());
                try (InputStream in = h.getInputStream()) {
                    return Pack.read(in, Pack.MAX);
                }
            } finally {
                h.disconnect();
            }
        });
    }

    /** Puts an engine in, if it is one of ours. Whatever is wrong with it leaves the one before in place. */
    static void take(Context c, java.util.concurrent.Callable<byte[]> from) {
        synchronized (Trial.class) {
            if (busy) return;
            busy = true;
        }
        problem = "";
        try {
            final byte[] b = from.call();
            final Pack p = open(c, b);
            final File next = new File(c.getFilesDir(), "engine.new");
            Files.write(next.toPath(), b);
            Files.move(next.toPath(), file(c).toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            forget();
            pack = p;
            Link.engine();
            Link.send();
        } catch (Exception e) {
            problem = e instanceof IOException && e.getMessage() != null ? e.getMessage() : String.valueOf(e);
        } finally {
            busy = false;
        }
    }

    /** Back to the engine in the app. */
    static void drop(Context c, String why) {
        synchronized (Trial.class) {
            pack = null;
            problem = why;
            file(c).delete();
            forget();
        }
        Link.engine();
        Link.send();
    }

    /** What the engine in use can be told. */
    static Choices choices() {
        final Pack p = pack;
        return p == null ? own : p.choices;
    }

    static void init(Context c) {
        try (InputStream in = c.getAssets().open("engine.txt")) {
            own = Choices.parse(new String(Pack.read(in, 1 << 20), java.nio.charset.StandardCharsets.UTF_8));
        } catch (IOException e) {  // it is in the app
            throw new IllegalStateException(e);
        }
    }

    /** Switches for one trial say nothing about the next engine, even under the same name. The ordinary ones stay as they are. */
    private static void forget() {
        final android.content.SharedPreferences.Editor e = Link.prefs.edit();
        for (String k : Link.prefs.getAll().keySet()) if (k.startsWith(Link.CHOICE + "FG_")) e.remove(k);
        e.apply();
    }

    private Trial() {
    }
}
