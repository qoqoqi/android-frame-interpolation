package local.fg.control;

import java.util.Map;
import java.util.TreeMap;
import java.util.function.Predicate;

/**
 * What the user's choices (../../live/engine.txt) mean for the picture: the plans, the size and the settings of Live. Part of the
 * engine; the app does not look at it. The rules between the choices are in engine.txt, too; the few repeated here only keep a
 * wrong combination from making a wrong plan. No Android here, so OptionsTest goes through every combination.
 */
final class Options {
    /** Refreshes from capture to picture: "3", "low" or "auto". */
    final String lead;
    final boolean light, small, fine, hud, more, even, bar, ease;

    Options(String lead, Predicate<String> chosen) {
        this.lead = "3".equals(lead) || "low".equals(lead) ? lead : "auto";
        light = chosen.test("light");
        even = chosen.test("even");
        small = chosen.test("small");
        fine = chosen.test("fine") && !light;
        hud = chosen.test("hud") && !light && !fine;
        more = chosen.test("more") && fine && even && !this.lead.equals("low");
        bar = chosen.test("bar");
        ease = chosen.test("ease");
    }

    /** The size the interpolation works at, for a screen of w x h. */
    int[] size(int w, int h) {
        return small ? Plan.smaller(w, h) : new int[]{w, h};
    }

    /**
     * Whether the interpolation may change to the light plan by itself while the chosen one is too much (live/ease.hpp). A switch
     * of its own: the light plan is the original method's, without HUD protection, so with the new method or HUD protection a
     * change takes away what was chosen for a while (a Y700 report). Whether that is worth it is for the user to say.
     */
    boolean eases() {
        return ease && !light;
    }

    byte[] plan(int w, int h) {
        return fine ? Plan.fine(w, h) : Plan.build(w, h, light, hud);
    }

    /** The settings of Live (docs/FLAGS.md). */
    Map<String, String> environment() {
        final Map<String, String> e = new TreeMap<>();
        if (lead.equals("low")) e.put("FG_LOW_LATENCY", "1");
        if (!even) e.put("FG_UNEVEN", "1");
        if (!bar) e.put("FG_KEEPBAR", "1");
        if (more) e.put("FG_MORE", "1");
        return e;
    }
}
