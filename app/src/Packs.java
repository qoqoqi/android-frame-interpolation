package local.fg.control;

import static local.fg.control.Lang.t;

import android.content.Context;
import android.content.SharedPreferences;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

/**
 * The engine that took the place of the one in the app, on the app's side, and the one before it to go back to. It stays until a
 * newer one, or a newer app, arrives; if it keeps stopping, the one before is back, and in the end the one in the app.
 */
final class Packs {
    static volatile Pack pack;
    private static volatile Pack before;
    private static volatile Choices own;  // of the engine in the app
    private static volatile int number;  // of the engine in the app
    static volatile String problem = "";
    static volatile boolean busy;
    private static final String FAILED = "engineFailed", LEFT = "engineLeft";

    private static File file(Context c) {
        return new File(c.getFilesDir(), "engine.dll");
    }

    private static File old(Context c) {
        return new File(c.getFilesDir(), "engine-before.dll");
    }

    /** The DLL as it was given out: it is kept whole, so there is one form of an engine everywhere. */
    private static Pack open(Context c, byte[] dll) throws IOException {
        final Pack p;
        try (InputStream in = c.getAssets().open("engine.cer")) {
            p = Pack.any(Pack.inside(dll), Pack.key(in));
        }
        p.dll = dll;
        if (!p.maker.isEmpty()) {
            if (!custom()) throw new IOException(t("이 앱을 만든 사람의 엔진이 아닙니다. 직접 만들었거나 믿는 사람이 만든 것이면 실험실에서 ‘직접 만든 엔진 허용’을 켜고 다시 넣으세요.", "This engine is not from the maker of this app. If you built it yourself or trust who did, turn on ‘Allow custom engines’ in the Lab and put it in again."));
            if (!makers().contains(p.maker)) throw new Unknown(p);
        } else if (p.number <= number) {  // the same one twice would only look like two
            throw new IOException(p.number < number ? t("앱에 든 엔진이 더 새것이라 쓰지 않습니다.", "Not used: the engine in the app is newer.")
                    : t("앱에 이미 들어 있는 엔진입니다.", "The app already has this engine."));
        }
        here(p.choices);
        return p;
    }

    /** By somebody the user has not been asked about. */
    private static final class Unknown extends IOException {
        final Pack pack;

        Unknown(Pack p) {
            super("maker");
            pack = p;
        }
    }

    /** An engine by a new maker, until the user has been asked about it. */
    static volatile Pack asking;

    /** Engines that somebody else built and signed may be put in. */
    static boolean custom() {
        return Link.prefs.getBoolean("custom", false);
    }

    private static java.util.Set<String> makers() {
        return new java.util.HashSet<>(Link.prefs.getStringSet("makers", new java.util.HashSet<>()));
    }

    /** The user trusts who made this one: it goes in, and later ones by the same key without a question. Not on the main thread. */
    static void trust(Context c, Pack p) {
        final java.util.Set<String> all = makers();
        all.add(p.maker);
        Link.prefs.edit().putStringSet("makers", all).apply();
        take(c, 0, () -> p.dll);
    }

    /** Turns custom engines on, or off: then none stays, and nobody is trusted any more. */
    static void custom(Context c, boolean on) {
        if (!on) {
            synchronized (Packs.class) {
                if (before != null && !before.maker.isEmpty()) {
                    before = null;
                    old(c).delete();
                }
            }
            if (foreign()) drop(c, "");
            problem = "";
        }
        final SharedPreferences.Editor e = Link.prefs.edit().putBoolean("custom", on);
        if (!on) e.remove("makers");
        e.apply();
    }

    /** The engine in use is not from the maker of this app. */
    static boolean foreign() {
        final Pack p = pack;
        return p != null && !p.maker.isEmpty();
    }

    /** Which choices are for this device. */
    private static void here(Choices c) {
        c.here(android.os.Build.MANUFACTURER, android.os.Build.SOC_MODEL, name -> {
            try {
                return Class.forName("android.os.ServiceManager").getMethod("getService", String.class).invoke(null, name) != null;
            } catch (ReflectiveOperationException | RuntimeException e) {
                return false;
            }
        });
    }

    /** What was put in before this process started. Not on the main thread. */
    static synchronized void load(Context c) {
        if (pack != null || !file(c).exists()) return;
        try {
            final Pack p = open(c, Files.readAllBytes(file(c).toPath()));
            if (old(c).exists()) try {
                before = open(c, Files.readAllBytes(old(c).toPath()));
            } catch (IOException e) {  // the app has overtaken this one
                old(c).delete();
            }
            pack = p;
        } catch (IOException e) {  // an update of the app has overtaken it, as a rule
            problem = Link.prefs.getBoolean("foreign", false) ? t("직접 만든 엔진을 뺐습니다. ", "The custom engine was taken out. ") + e.getMessage() : "";
            file(c).delete();
            old(c).delete();
        }
    }

    /** The number of the engine in use. */
    static int number() {
        final Pack p = pack;
        return p == null ? number : p.number;
    }

    /** For the first line of a report: which engine, without having to unpack the diagnostics. */
    static String label() {
        final Pack p = pack;
        return Feedback.engine(number(), p == null ? "" : p.name, foreign(), trying());
    }

    /** The one to go back to, for the button. */
    static String before() {
        final Pack p = before;
        return p != null && !p.maker.isEmpty() ? t("직접 만든 엔진 ", "custom engine ") + p.name : t("엔진 ", "engine ") + (p == null ? number : p.number);
    }

    /** What is new in the engine in use, wherever it came from; "" if nobody has said. */
    static String about() {
        final Pack p = pack;
        if (p != null) return t(p.korean, p.english);
        final News n = Update.news();
        final News.Engine e = n == null ? null : n.about(number);
        return e == null ? "" : t(e.korean, e.english);
    }

    /** The engine to offer, or null. */
    static News.Engine offer() {
        final News n = Update.news();
        final java.util.Set<Integer> not = new java.util.HashSet<>();
        not.add(Link.prefs.getInt(FAILED, 0));
        not.add(Link.prefs.getInt(LEFT, 0));
        return n == null || foreign() ? null : n.above(number(), trials(), not);
    }

    static boolean trials() {
        return Link.prefs.getBoolean("trials", false);
    }

    /** In use, but not given out for everyone. */
    static boolean trying() {
        final Pack p = pack;
        final News n = Update.news();
        return p != null && p.maker.isEmpty() && (n == null || !n.settled(p.number));
    }

    /** The user looks again: an engine left by hand may be offered once more. One that kept stopping is not. */
    static void again() {
        Link.prefs.edit().remove(LEFT).apply();
    }

    static String tag(int number) {
        return "engine-" + (Which.EDITION.equals("general") ? "" : Which.EDITION + "-") + number;
    }

    /** From the button: the engine offered. Not on the main thread. */
    static void fetch(Context c) {
        final News.Engine e = offer();
        if (e != null) take(c, e.number, () -> {
            final HttpURLConnection h = Update.open(Update.RELEASES + "download/" + tag(e.number) + "/frame-interpolation.dll");
            try {
                if (h.getResponseCode() != 200) throw new IOException(t("엔진을 받지 못했습니다. 응답 ", "Could not download the engine. Response ") + h.getResponseCode());
                try (InputStream in = h.getInputStream()) {
                    return Pack.read(in, Pack.MAX);
                }
            } catch (java.net.SocketException | java.net.UnknownHostException | java.net.SocketTimeoutException | javax.net.ssl.SSLException x) {
                throw new IOException(t("엔진을 받지 못했습니다. 인터넷 연결을 확인하고 다시 누르세요.", "Could not download the engine. Check the internet connection and press again."));
            } finally {
                h.disconnect();
            }
        });
    }

    /** Puts in an engine, a DLL, if it is one of ours. Whatever is wrong with it leaves the one before in place. `want`: its number, 0 for any. */
    static void take(Context c, int want, java.util.concurrent.Callable<byte[]> from) {
        synchronized (Packs.class) {
            if (busy) return;
            busy = true;
        }
        problem = "";
        try {
            final Pack p = open(c, from.call());
            if (want != 0 && p.number != want) throw new IOException(t("받은 엔진의 번호가 다릅니다: ", "The engine has another number: ") + p.number);
            final File next = new File(c.getFilesDir(), "engine-new.dll");
            Files.write(next.toPath(), p.dll);
            synchronized (Packs.class) {
                final Pack was = pack;
                if (was != null && !was.id.equals(p.id)) {
                    move(file(c), old(c));
                    before = was;
                }
                move(next, file(c));
                forget();
                pack = p;
                Link.prefs.edit().putBoolean("foreign", foreign()).apply();
            }
            Link.engine();
            Link.send();
        } catch (Unknown e) {
            asking = e.pack;
        } catch (Exception e) {
            problem = e instanceof IOException && e.getMessage() != null ? e.getMessage() : String.valueOf(e);
        } finally {
            busy = false;
        }
    }

    private static void move(File from, File to) throws IOException {
        Files.move(from.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
    }

    /** Back to the engine before, or to the one in the app. `why`: it kept stopping; "" if the user wants it so. */
    static void drop(Context c, String why) {
        synchronized (Packs.class) {
            final Pack was = pack, to = before;
            if (was == null) return;
            if (was.maker.isEmpty()) Link.prefs.edit().putInt(why.isEmpty() ? LEFT : FAILED, was.number).apply();
            pack = null;
            before = null;
            file(c).delete();
            if (to != null) try {
                move(old(c), file(c));
                pack = to;
            } catch (IOException e) {  // then the one in the app
                old(c).delete();
            }
            problem = why.isEmpty() ? "" : (pack == null ? t("받은 엔진이 계속 멈춰 앱에 든 엔진으로 돌아왔습니다. ", "The downloaded engine kept stopping, so the one in the app is back. ")
                    : t("새 엔진이 계속 멈춰 직전 엔진으로 돌아왔습니다. ", "The new engine kept stopping, so the one before it is back. ")) + why;
            forget();
            Link.prefs.edit().putBoolean("foreign", foreign()).apply();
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
            final String said = new String(Pack.read(in, 1 << 20), java.nio.charset.StandardCharsets.UTF_8);
            for (String l : said.split("\n")) if (l.startsWith("number ")) number = Integer.parseInt(l.substring(7).trim());
            final Choices ours = Choices.parse(said);
            here(ours);
            own = ours;
        } catch (IOException e) {  // it is in the app
            throw new IllegalStateException(e);
        }
    }

    /** Switches for one trial say nothing about the next engine, even under the same name. The ordinary ones stay as they are. */
    private static void forget() {
        final SharedPreferences.Editor e = Link.prefs.edit();
        for (String k : Link.prefs.getAll().keySet()) if (k.startsWith(Link.CHOICE + "FG_")) e.remove(k);
        e.apply();
    }

    private Packs() {
    }
}
