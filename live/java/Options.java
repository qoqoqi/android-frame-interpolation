package local.fg.control;

import java.util.Map;
import java.util.TreeMap;
import java.util.function.Predicate;

/**
 * What the user's choices (../../live/engine.txt) mean for the picture: the size and the settings of Live. Part of the
 * engine; the app does not look at it. The rules between the choices are in engine.txt, too; the few repeated here only keep a
 * wrong combination from making a wrong plan. No Android here, so OptionsTest goes through every combination.
 */
final class Options {
    /** Refreshes from capture to picture: "3", "low" or "auto". */
    final String lead;
    /** Frames a second the output is filled up to: "60", "120" or "" for twice the game. */
    final String goal;
    final boolean small, even, bar, sharp, dense;

    Options(String lead, String more, Predicate<String> chosen) {
        this.lead = "3".equals(lead) || "low".equals(lead) ? lead : "auto";
        even = chosen.test("even");
        small = chosen.test("small");
        // "1" is 120: up to engine 6 this was a switch for 120 fps, and who had it on keeps that
        goal = this.lead.equals("low") ? "" : "1".equals(more) ? "120" : "60".equals(more) ? "60" : "";
        bar = chosen.test("bar");
        sharp = chosen.test("sharp");
        dense = chosen.test("dense");
    }

    /** The size the interpolation works at, for a screen of w x h. */
    int[] size(int w, int h) {
        return small ? Plan.smaller(w, h) : new int[]{w, h};
    }

    byte[] plan(int w, int h) {
        return Plan.fine(w, h, dense);
    }

    /** The settings of Live (docs/FLAGS.md). */
    Map<String, String> environment() {
        final Map<String, String> e = new TreeMap<>();
        if (lead.equals("low")) e.put("FG_LOW_LATENCY", "1");
        if (!even) e.put("FG_UNEVEN", "1");
        if (!bar) e.put("FG_KEEPBAR", "1");
        if (!goal.isEmpty()) e.put("FG_GOAL", goal);
        if (sharp) e.put("FG_SHARP", "1");
        return e;
    }
}
