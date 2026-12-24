package local.fg.control;

import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.function.Predicate;

/**
 * What of the user's choices for the picture applies, given all the others. The one place with these rules: the broker starts the
 * interpolation from it and the app greys out what it says does not apply. No Android here, so OptionsTest goes through every combination.
 *
 * The light mode goes before the method, the method before its own extras: HUD protection, the shorter search and VRS belong to the usual
 * method (the finer one draws so little that VRS costs more than it saves: docs/GPU_SAVER.md), a picture for every refresh to the finer one, and only at an even pace. The app keeps such choices from clashing (with()), so that each can have a
 * switch of its own. What does not apply because of the light or the low latency mode stays chosen, for when it does again.
 *
 * BFI (black frame insertion) goes before all of that: where an interpolated picture would go, a black one goes instead, so
 * nothing is searched or drawn and the method and its extras do not apply. They stay chosen, as with the light mode. Which
 * apps get BFI instead of interpolation is the broker's business (per chosen game, or this switch when always on).
 */
final class Options {
    /** The names of the choices, in the preferences and on the way to the broker. */
    static final String[] KEYS = {"light", "small", "fine", "hud", "save", "vrs", "more", "even", "bar", "marks", "bfi"};
    /** The ones still being tried, all off at first. */
    static final String[] LAB = {"small", "fine", "hud", "save", "vrs", "more", "bfi"};
    private static final Set<String> ON = Set.of("even", "bar");

    /** Refreshes from capture to picture: "3", "low" or "auto". */
    final String lead;
    final boolean light, small, fine, hud, save, vrs, more, even, bar, marks, bfi;
    private final Predicate<String> chosen;

    Options(String lead, Predicate<String> chosen) {
        this.chosen = chosen;
        this.lead = "3".equals(lead) || "low".equals(lead) ? lead : "auto";
        light = chosen.test("light");
        even = chosen.test("even");
        small = chosen.test("small");
        bfi = chosen.test("bfi");
        fine = chosen.test("fine") && !light && !bfi;
        hud = chosen.test("hud") && !light && !fine && !bfi;
        save = chosen.test("save") && !light && !fine && !bfi;
        vrs = chosen.test("vrs") && !light && !fine && !bfi;
        more = chosen.test("more") && fine && even && !this.lead.equals("low");
        bar = chosen.test("bar");
        marks = chosen.test("marks");
    }

    /** The same choices for an app that gets BFI, or one that does not, whatever the lab switch says. */
    Options bfi(boolean on) {
        return new Options(lead, k -> k.equals("bfi") ? on : chosen.test(k));
    }

    /** What a choice is before the user makes one. */
    static boolean initial(String key) {
        return ON.contains(key);
    }

    /** What changes when the user turns a choice on or off: the choice itself, and those that cannot be with it or not without it. */
    static Map<String, Boolean> with(String key, boolean on, Predicate<String> chosen) {
        final Map<String, Boolean> e = new TreeMap<>();
        if (on && (key.equals("fine") || key.equals("more"))) {
            e.put("fine", true);
            e.put("hud", false);
            e.put("save", false);
            e.put("vrs", false);
            if (key.equals("more")) e.put("even", true);
        } else if (on && (key.equals("hud") || key.equals("save") || key.equals("vrs")) || !on && key.equals("fine")) {
            e.put("fine", false);
            e.put("more", false);
        } else if (!on && key.equals("even")) {
            e.put("more", false);
        }
        e.put(key, on);
        e.entrySet().removeIf(x -> chosen.test(x.getKey()) == x.getValue());
        return e;
    }

    /** Choices made up to 0.21, where some hid others and VRS came with the saver, as the ones that had an effect. */
    static Map<String, Boolean> since021(Predicate<String> chosen) {
        final boolean fine = chosen.test("fine"), save = chosen.test("save") && !fine, hud = chosen.test("hud") && !fine;
        return Map.of("hud", hud, "save", save, "vrs", save && !hud, "more", chosen.test("more") && fine && chosen.test("even"));
    }

    /** The size the interpolation works at, for a screen of w x h. */
    int[] size(int w, int h) {
        return small ? Plan.smaller(w, h) : new int[]{w, h};
    }

    byte[] plan(int w, int h) {
        return fine ? Plan.fine(w, h) : Plan.build(w, h, light, hud, save);
    }

    /** The settings of Live (docs/FLAGS.md). */
    Map<String, String> environment() {
        final Map<String, String> e = new TreeMap<>();
        if (lead.equals("low")) e.put("FG_LOW_LATENCY", "1");
        if (!marks) e.put("FG_NOMARKS", "1");
        if (!even) e.put("FG_UNEVEN", "1");
        if (!bar) e.put("FG_KEEPBAR", "1");
        if (vrs) e.put("FG_COARSE", "1");
        if (more) e.put("FG_MORE", "1");
        if (bfi) e.put("FG_BFI", "1");
        return e;
    }

    /** Whether a running interpolation can go on with these. */
    boolean same(Options o) {
        return lead.equals(o.lead) && light == o.light && small == o.small && fine == o.fine && hud == o.hud && save == o.save && vrs == o.vrs && more == o.more
                && even == o.even && bar == o.bar && marks == o.marks && bfi == o.bfi;
    }
}
