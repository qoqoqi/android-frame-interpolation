package local.fg.control;

import java.util.Arrays;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

public class OptionsTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void apply(Set<String> on, Map<String, Boolean> change) {
        for (Map.Entry<String, Boolean> e : change.entrySet()) if (e.getValue()) on.add(e.getKey()); else on.remove(e.getKey());
    }

    /** No choice that another one hides, but for the light and the low latency mode. */
    private static boolean calm(Set<String> on) {
        if (on.contains("more") && (!on.contains("even") || on.contains("pause30"))) return false;
        return on.contains("fine") ? !on.contains("hud") : !on.contains("more");
    }

    public static void main(String[] args) {
        final int n = Options.KEYS.length;
        final byte[] fine = Plan.fine(1280, 720);
        final byte[][] usual = new byte[4][];
        for (int k = 0; k < 4; ++k) usual[k] = Plan.build(1280, 720, (k & 1) != 0, (k & 2) != 0);
        for (String lead : new String[]{"auto", "low", "3"}) for (int mask = 0; mask < 1 << n; ++mask) {
            final Set<String> on = new HashSet<>();
            for (int k = 0; k < n; ++k) if ((mask >> k & 1) != 0) on.add(Options.KEYS[k]);
            final Options o = new Options(lead, on::contains);
            final String at = lead + " " + on;
            // as the broker decided it in 0.21, written out
            final boolean light = on.contains("light"), f = on.contains("fine"), hud = on.contains("hud"), low = lead.equals("low");
            check(Arrays.equals(o.plan(1280, 720), f && !light ? fine : usual[(light ? 1 : 0) + (hud ? 2 : 0)]), "plan: " + at);
            final Map<String, String> e = o.environment();
            check(e.containsKey("FG_MORE") == (on.contains("more") && f && on.contains("even") && !light && !low), "more: " + at);  // Live ignored it with low latency
            check(e.containsKey("FG_LOW_LATENCY") == low, at);
            check(e.containsKey("FG_PAUSE30") == (on.contains("pause30") && !o.more), "pause30: " + at);
            check(e.containsKey("FG_UNEVEN") != on.contains("even") && e.containsKey("FG_KEEPBAR") != on.contains("bar"), at);
            check((o.size(1920, 1080)[0] == 1440) == on.contains("small"), "size: " + at);
            // never two methods at once, and nothing that was not chosen
            check(!(o.fine && (o.hud || o.light)) && !(o.light && (o.hud || o.more)), at);
            check(o.same(new Options(lead, on::contains)), at);
            check(o.eases() == (on.contains("ease") && !light), "eases: " + at);  // its own switch, whatever else is chosen
            // choices of 0.21 give the same as before, and nothing hides another any more
            final Set<String> now = new HashSet<>(on);
            apply(now, Options.since021(on::contains));
            final Options q = new Options(lead, now::contains);
            check(Arrays.equals(q.plan(1280, 720), o.plan(1280, 720)) && q.more == o.more && (calm(now) || on.contains("pause30")), "since 0.21: " + at);
            // whatever is pressed, it applies, and still nothing hides another
            if (calm(on)) for (String key : new String[]{"small", "fine", "hud", "more", "pause30", "even"}) for (boolean to : new boolean[]{false, true}) {
                final Set<String> next = new HashSet<>(on);
                apply(next, Options.with(key, to, on::contains));
                check(calm(next) && next.contains(key) == to && next.contains("small") == (key.equals("small") ? to : on.contains("small")), key + " " + to + ": " + at);
            }
        }
        final Options none = new Options("nonsense", Options::initial);
        check(none.lead.equals("auto") && none.even && none.bar && !none.light && none.eases(), "initial");
        for (String k : Options.LAB) check(!Options.initial(k) && Arrays.asList(Options.KEYS).contains(k), k);
        // a choice that does not apply must not restart the interpolation; one that does must
        final Options a = new Options("auto", Set.of("fine")::contains);
        check(a.same(new Options("auto", Set.of("fine", "hud")::contains)) && !a.same(new Options("auto", Set.of("fine", "more", "even")::contains)), "restart");
        check(a.same(new Options("auto", Set.of("fine", "vrr")::contains)), "the screen rate needs no restart");
        System.out.println((3 << n) + " combinations of the options ok");
    }
}
