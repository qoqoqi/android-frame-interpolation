package local.fg.control;

import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.SystemClock;

import java.util.Arrays;
import java.util.HashSet;
import java.util.Set;
import java.util.function.Consumer;
import java.util.function.Function;

/**
 * What the engine does beside the interpolation itself, for as long as the app is connected: keeping the screen at 120 Hz, and
 * going back to the GPU when the NPU fails (Npu).
 * It lives in the broker, in a class loader of its own, so that it is changed with the engine and not with the app. The broker
 * knows none of it: it says what happens (apply) and hands on what comes back. docs/ENGINE_PACK.md has the contract.
 * Everything runs on the main thread of the broker.
 */
public final class Features implements Function<Bundle, Bundle> {
    /** Choices that are for this class: a change of them does not have to start the interpolation anew. */
    private static final Set<String> OWN = new HashSet<>(Arrays.asList("hold"));

    private final String classpath;
    private final Consumer<String> tell;  // a line to the interpolation
    private final Handler main = new Handler(Looper.getMainLooper());

    // wanted
    private String others = "";  // the choices that are not for us
    private boolean hold;

    private boolean running;
    private String rate = "";
    private final Rate screen = new Rate();
    private final Pin pin = new Pin();  // whether the game is slow enough to want 120 Hz
    private final Npu npu = new Npu();
    private String npuSaid = "";    // what it was doing when it ended
    private boolean pinned;
    private float hz;               // what the interpolation knows
    private int heat;               // 0: no limit, 1: limited, 2: limit replaced
    private boolean full;           // the game has as many pictures as the limited screen can show
    private long broughtAt;         // when changed() last asked for 120 Hz
    private int brought;            // how often it did in this interpolation
    private long retryRateAt;       // back off after a display service error

    /** `dir`: the files of this engine. `classpath`: this class and the others of the engine. */
    public Features(String dir, String classpath, Consumer<String> tell) {
        this.classpath = classpath;
        this.tell = tell;
        if (android.os.Build.VERSION.SDK_INT >= 34) new Thread(() -> System.out.println("system display library: " + (servers()
                ? "ok" : "unusable, so no refresh rate control and a DisplayManager mirror (" + ServerJars.note + ")"))).start();
    }

    @Override
    public Bundle apply(Bundle in) {
        final Bundle out = new Bundle();
        switch (in.getString("do", "")) {
            case "set":  // the user's choices; `restart`: the interpolation has to start anew for them
                out.putBoolean("restart", set(in.getString("chosen", ""), in.getString("touched", "")));
                break;
            case "front":  // another app is in front
                npu.fresh();
                reset();
                break;
            case "start":  // the interpolation is about to start; `environment`: what it is told
                out.putBundle("environment", environment());
                rate = "";
                hz = 0;
                break;
            case "line":  // the interpolation says something
                line(in.getString("line", ""));
                break;
            case "tick":  // once a second
                running = in.getBoolean("running");
                rate();
                status(out);
                break;
            case "stopped":  // the interpolation has ended, or is ending
                npuSaid = npu.said();
                npu.stopped();
                reset();
                break;
            case "ended":  // by itself
                if (!npu.failed(npuSaid, in.getInt("exit"), SystemClock.elapsedRealtime())) break;
                System.out.println("npu: stopped, going on with the GPU, " + in.getString("why", ""));
                out.putBoolean("again", true);
                break;
            case "close":  // another engine takes over, or the broker ends
                free();
                break;
            default:  // of a newer app
        }
        return out;
    }

    private boolean set(String chosen, String touched) {
        final StringBuilder b = new StringBuilder();
        final Set<String> on = new HashSet<>(Arrays.asList(chosen.split(" ")));
        for (String w : chosen.split(" ")) if (!OWN.contains(w)) b.append(w).append(' ');
        final boolean other = !b.toString().equals(others);
        others = b.toString();
        if (hold && !on.contains("hold")) reset();
        hold = on.contains("hold");
        npu.wanted(on.contains("npu"), (" " + touched + " ").contains(" npu "));
        return other;
    }

    /** What the app shows: `say` after the numbers, `notes` by the name of a choice. Korean, "|", English. */
    private void status(Bundle out) {
        final String n = npu.note();
        if (n != null) {
            final Bundle notes = new Bundle();
            notes.putString("npu", n);
            out.putBundle("notes", notes);
        }
        if (running && heat != 0) out.putString("say", heat == 2 ? "기기가 뜨겁습니다. 120Hz를 유지하고 있습니다.|The device is hot. 120 Hz is being kept."
                : "기기가 뜨거워 화면이 60Hz로 제한되었습니다.|The device is hot, so the screen is limited to 60 Hz.");
    }

    private Bundle environment() {
        final Bundle e = new Bundle();
        // Waits for the trial if it still runs (it ended long before any game, as a rule).
        if (android.os.Build.VERSION.SDK_INT >= 34 && !servers()) e.putString("FG_NO_SERVERS", "1");
        if (npu.start(false, SystemClock.elapsedRealtime())) e.putString("FG_NPU", "1");
        return e;
    }

    private void line(String l) {
        if (l.startsWith("SCREEN ")) changed(Float.parseFloat(l.substring(7)));
        else if (l.startsWith("tell npu ")) npu.said(l.substring(9));
        else if (l.startsWith("FPS ")) {
            rate = l.replace(" rest", "");
            pin.rate(l);
        }
    }

    /** Whether the system display library may be loaded here (see ServerJars). The first call tries; later ones wait for that answer. */
    private boolean servers() {
        return ServerJars.check(new String[]{"/system/bin/app_process", "/", "--nice-name=fg_probe", ServerJars.class.getName()}, java.util.Map.of("CLASSPATH", classpath), 10000);
    }

    // "hold" keeps the screen at 120 Hz while the interpolation runs, for three reasons.
    // A slow game (up to 60 fps): 60 fps does not fit evenly into 144 or 165 Hz, and some apps let the screen fall to 60 Hz (Pin).
    // A hot device is limited to 60 Hz. Either we lift that while the interpolation runs, or it has to know. Some systems also
    // limit single games (a Lenovo tablet: Genshin Impact). At 60 Hz a 60 fps game leaves no room for new frames, so that
    // limit is lifted, too, but only once the game was seen to fill the screen.
    private void rate() {
        // not before the trial in ServerJars has ended, and never where it found the library would end this process
        if (android.os.Build.VERSION.SDK_INT >= 34 && !Boolean.TRUE.equals(ServerJars.known())) return;
        if (SystemClock.elapsedRealtime() < retryRateAt) {
            free();  // retry a failed release even when rate detection is disabled
            return;
        }
        try {
            if (retryRateAt != 0) {
                screen.release();
                retryRateAt = 0;
            }
            final boolean hot = Rate.thermal() >= Rate.HOT;
            if (!running) {
                screen.release();
                if (!hot) screen.cool();
                pin.reset();
                pinned = false;
                heat = 0;
                hz = 0;
                full = false;
                brought = 0;
                return;
            }
            boolean held = false, pins = false;
            final boolean tired = pin.tired(SystemClock.elapsedRealtime());
            if (tired) full = false;  // nor by the other way
            if (hold && full) held = full = screen.hold(false, pin.fell());
            else if (hold && hot) held = screen.hold(true, pin.fell());
            else if (hot) screen.release();  // the heat limit stands
            if (hold && !hot && !held && pin.wanted() && !tired) pins = screen.pin(pin.fell(), pin.again());
            if (!hot && !held && !pins) screen.cool();
            if (pins != pinned) System.out.println("screen: " + (pins ? "kept at 120 Hz for a game at " : "back to its own rate, game at ") + rate);
            final boolean before = pinned && pins, fell = pin.fell();
            pinned = pins;
            final float now = screen.now();
            if (before) {
                pin.kept(now);
                if (pin.left() == 1) tooOften(SystemClock.elapsedRealtime());
            } else pin.screen(hot && !held ? 0 : now);  // held and still at 60 Hz: an app in front asks for it
            if (!fell && pin.fell()) System.out.println("screen: at " + now + " Hz with a game at " + rate + ", apps may not ask for less from now on");
            else if (pin.left() == 1 || pin.left() == 10 || pin.left() == 30) System.out.println("screen: left 120 Hz all the same, for " + pin.left() + " s, asking again (" + screen.both() + ")");
            heat = !hot ? 0 : held ? 2 : now < 61 ? 1 : 0;
            final String[] in = rate.split(" ");
            if (hold && !held && !pins && !tired && in.length > 1 && Pin.fills(Integer.parseInt(in[1]), now)) full = true;  // from the next second on
            if (now > 0 && Math.abs(now - hz) > 1) {
                if (hz > 0) System.out.println("screen: " + hz + " -> " + now + " Hz, hot " + hot + ", held " + held + ", pinned " + pins);
                tell.accept("HZ " + now);
                hz = now;
            }
        } catch (Throwable e) {
            System.out.println("refresh rate: " + cause(e));
            retryRateAt = SystemClock.elapsedRealtime() + 30000;
            reset();
        }
    }

    private boolean tooOften(long t) {
        if (!pin.fallen(t)) return false;
        System.out.println("screen: falls too often, left alone for a while");
        return true;
    }

    /** The screen has just changed its rate. While it is kept at 120 Hz it is brought back at once, not at the next look. */
    private void changed(float to) {
        final long t = SystemClock.elapsedRealtime();
        if (!pinned || retryRateAt != 0 || pin.tired(t) || !pin.dropped(to)) return;
        if (tooOften(t) || t - broughtAt < 200) return;  // then rate() lets go of it
        broughtAt = t;
        try {
            if (!screen.pin(true, true)) return;
            final int n = ++brought;
            if (n > 3 && n % 50 != 0) return;
            main.postDelayed(() -> {
                try {
                    System.out.println("screen: fell to " + to + " Hz, asked for 120 Hz at once (" + n + "), now " + screen.both());
                } catch (Throwable e) {
                    System.out.println("refresh rate: " + cause(e));
                }
            }, 300);
        } catch (Throwable e) {
            System.out.println("refresh rate: " + cause(e));
            retryRateAt = t + 30000;
            reset();
        }
    }

    private void reset() {
        pin.reset();
        pinned = false;
        full = false;
        heat = 0;
        hz = 0;
        rate = "";
        free();
    }

    private void free() {
        try {
            screen.release();
        } catch (Throwable e) {
            if (retryRateAt == 0) retryRateAt = SystemClock.elapsedRealtime() + 30000;
            System.out.println("refresh rate: " + cause(e));
        }
    }

    private static Throwable cause(Throwable e) {
        return e.getCause() != null ? e.getCause() : e;
    }
}
