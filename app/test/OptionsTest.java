package local.fg.control;

import java.util.Arrays;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

public class OptionsTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) {
        final int n = Options.KEYS.length;
        final byte[] fine = Plan.fine(1280, 720);
        final byte[][] usual = new byte[8][];
        for (int k = 0; k < 8; ++k) usual[k] = Plan.build(1280, 720, (k & 1) != 0, (k & 2) != 0, (k & 4) != 0);
        for (String lead : new String[]{"auto", "low", "3"}) for (int mask = 0; mask < 1 << n; ++mask) {
            final Set<String> on = new HashSet<>();
            for (int k = 0; k < n; ++k) if ((mask >> k & 1) != 0) on.add(Options.KEYS[k]);
            final Options o = new Options(lead, on::contains);
            final String at = lead + " " + on;
            // as the broker decided it in 0.21, written out
            final boolean light = on.contains("light"), f = on.contains("fine"), hud = on.contains("hud"), save = on.contains("save"), low = lead.equals("low");
            check(Arrays.equals(o.plan(1280, 720), f && !light ? fine : usual[(light ? 1 : 0) + (hud ? 2 : 0) + (save ? 4 : 0)]), "plan: " + at);
            final Map<String, String> e = o.environment();
            check(e.containsKey("FG_COARSE") == (save && !light && !hud && !f), "coarse: " + at);
            check(e.containsKey("FG_MORE") == (on.contains("more") && f && !light && !low), "more: " + at);  // Live ignored it with low latency
            check(e.containsKey("FG_LOW_LATENCY") == low && e.containsKey("FG_NOMARKS") != on.contains("marks"), at);
            check(e.containsKey("FG_UNEVEN") != on.contains("even") && e.containsKey("FG_KEEPBAR") != on.contains("bar"), at);
            check((o.size(1920, 1080)[0] == 1440) == on.contains("small"), "size: " + at);
            // never two methods at once, and nothing that was not chosen
            check(!(o.fine && (o.hud || o.save || o.light)) && !(o.light && (o.hud || o.save || o.more)), at);
            check(o.same(new Options(lead, on::contains)), at);
        }
        final Options none = new Options("nonsense", Options::initial);
        check(none.lead.equals("auto") && none.even && none.bar && !none.marks && !none.light, "initial");
        for (String k : Options.LAB) check(!Options.initial(k) && Arrays.asList(Options.KEYS).contains(k), k);
        // a choice that does not apply must not restart the interpolation; one that does must
        final Options a = new Options("auto", Set.of("fine")::contains);
        check(a.same(new Options("auto", Set.of("fine", "hud", "save")::contains)) && !a.same(new Options("auto", Set.of("fine", "more")::contains)), "restart");
        System.out.println((3 << n) + " combinations of the options ok");
    }
}
