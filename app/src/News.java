package local.fg.control;

import java.util.ArrayList;
import java.util.List;

/**
 * What there is to get: one small text file on GitHub that names the newest apps and every engine (docs/ENGINE_PACK.md). It only
 * says what to ask for. Whether a file is ours is up to its signature, so a wrong list can do no more than offer nothing.
 */
final class News {
    /** The first line of the list. Anything else, such as the page of a hotel's Wi-Fi, is not the list. */
    static final String HEAD = "frame-interpolation updates 1";

    static final class Engine {
        final int number;
        final boolean trial;
        final String korean, english;  // what is new in it

        private Engine(int number, boolean trial, String korean, String english) {
            this.number = number;
            this.trial = trial;
            this.korean = korean;
            this.english = english;
        }
    }

    /** The newest app of this kind, or "" where the list has none. */
    final String app;
    /** Only those of this edition that this app can run. */
    final List<Engine> engines;

    private News(String app, List<Engine> engines) {
        this.app = app;
        this.engines = engines;
    }

    /** `kind` is of the app, `edition` of its engines: a test build beside the app runs those of the ordinary one. Null for what is not the list. */
    static News read(String text, String kind, String edition, int api) {
        final String[] lines = text.split("\r?\n");
        if (!lines[0].equals(HEAD)) return null;
        String app = "";
        final List<Engine> engines = new ArrayList<>();
        for (String l : lines) {  // a line this app does not know is for a later one
            final String[] w = l.split(" ", 6);
            if (l.matches("app [a-z]+ \\d{1,4}(\\.\\d{1,4}){1,3}")) {
                if (w[1].equals(kind) && (app.isEmpty() || newer(w[2], app))) app = w[2];
            } else if (l.matches("engine [a-z]+ \\d{1,6} \\d{1,6} (final|trial) .*")) {
                if (!w[1].equals(edition) || Integer.parseInt(w[2]) != api) continue;
                final String[] said = w[5].split("\\|", 2);
                engines.add(new Engine(Integer.parseInt(w[3]), w[4].equals("trial"), said[0], said[said.length - 1]));
            }
        }
        return new News(app, engines);
    }

    /** The newest engine above the one in use, or null. `not`: one that kept stopping here, or that the user has just left. */
    Engine above(int number, boolean trials, java.util.Set<Integer> not) {
        Engine best = null;
        for (Engine e : engines)
            if (e.number > number && (trials || !e.trial) && !not.contains(e.number) && (best == null || e.number > best.number)) best = e;
        return best;
    }

    /** What the list says about this one, or null. */
    Engine about(int number) {
        for (Engine e : engines) if (e.number == number) return e;
        return null;
    }

    /** Given out for everyone, and not just to try. */
    boolean settled(int number) {
        final Engine e = about(number);
        return e != null && !e.trial;
    }

    /** 0.10 comes after 0.9. */
    static boolean newer(String a, String b) {
        final String[] x = a.split("\\."), y = b.split("\\.");
        for (int i = 0; i < Math.max(x.length, y.length); ++i) {
            final int d = (i < x.length ? Integer.parseInt(x[i]) : 0) - (i < y.length ? Integer.parseInt(y[i]) : 0);
            if (d != 0) return d > 0;
        }
        return false;
    }
}
