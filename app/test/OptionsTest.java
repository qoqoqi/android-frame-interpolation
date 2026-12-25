package local.fg.control;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;

/** The list of choices the engine gives the app (live/engine.txt), and what the engine makes of what comes back. */
public class OptionsTest {
    private static final String[] KEYS = {"light", "small", "fine", "hud", "more", "even", "bar", "ease"};

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    /** No choice that another one hides, but for the light and the low latency mode. */
    private static boolean calm(Set<String> on) {
        if (on.contains("more") && !on.contains("even")) return false;
        return on.contains("fine") ? !on.contains("hud") : !on.contains("more");
    }

    /** The rules as they were written in the app up to 0.23. */
    private static Map<String, String> before(String key, boolean on, Set<String> now) {
        final Map<String, Boolean> e = new TreeMap<>();
        if (on && (key.equals("fine") || key.equals("more"))) {
            e.put("fine", true);
            e.put("hud", false);
            if (key.equals("more")) e.put("even", true);
        } else if (on && key.equals("hud") || !on && key.equals("fine")) {
            e.put("fine", false);
            e.put("more", false);
        } else if (!on && key.equals("even")) {
            e.put("more", false);
        }
        e.put(key, on);
        final Map<String, String> r = new TreeMap<>();
        for (Map.Entry<String, Boolean> x : e.entrySet()) if (now.contains(x.getKey()) != x.getValue()) r.put(x.getKey(), x.getValue() ? "1" : "0");
        return r;
    }

    private static boolean same(Options a, Options b) {
        return a.lead.equals(b.lead) && a.environment().equals(b.environment()) && a.eases() == b.eases() && Arrays.equals(a.size(1920, 1080), b.size(1920, 1080)) && Arrays.equals(a.plan(1280, 720), b.plan(1280, 720));
    }

    /** As Engine reads it. */
    private static Options read(String words) {
        final Set<String> on = new HashSet<>(Arrays.asList(words.split(" ")));
        String lead = "auto";
        for (String w : on) if (w.startsWith("lead=")) lead = w.substring(5);
        return new Options(lead, on::contains);
    }

    public static void main(String[] args) throws Exception {
        final String text = new String(Files.readAllBytes(Paths.get(args[0])), StandardCharsets.UTF_8);
        final Choices c = Choices.parse(text);
        for (String l : text.split("\n")) check(l.matches("(#|section |switch |choice |option |needs |never |mutes ).*"), "an unknown line: " + l);
        for (Choices.Item i : c.items) {
            check(i.page.equals("picture") || i.page.equals("lab"), "page: " + i.page);
            for (Choices.Item w : i.several() ? i.options : java.util.List.of(i)) for (String[] x : new String[][]{{w.korean, w.english}, {w.aboutKorean, w.aboutEnglish}})
                check(w.heading() && x == null || x[0].isEmpty() && x[1].isEmpty() && w.heading() || x[0].matches("(?s).*[가-힣].*") && !x[1].isEmpty() && !x[1].matches("(?s).*[가-힣].*"), "words: " + w.key + " " + x[0]);
        }
        final Set<String> all = new HashSet<>(Arrays.asList(KEYS));
        all.add("lead");
        check(c.keys().equals(all), "Options and engine.txt know different choices: " + c.keys());
        for (String k : c.keys()) check(c.item(k).first.equals(k.equals("lead") ? "auto" : k.equals("even") || k.equals("bar") || k.equals("ease") ? "1" : "0"), "first: " + k);
        check(c.words(k -> null).equals("lead=auto even ease bar") && c.words(k -> "nonsense").equals(c.words(k -> null)), "at first: " + c.words(k -> null));

        final int n = KEYS.length;
        final byte[] fine = Plan.fine(1280, 720);
        final byte[][] usual = new byte[4][];
        for (int k = 0; k < 4; ++k) usual[k] = Plan.build(1280, 720, (k & 1) != 0, (k & 2) != 0);
        for (String lead : new String[]{"auto", "low", "3"}) for (int mask = 0; mask < 1 << n; ++mask) {
            final Set<String> on = new HashSet<>();
            final Map<String, String> kept = new HashMap<>(Map.of("lead", lead));
            for (int k = 0; k < n; ++k) {
                if ((mask >> k & 1) != 0) on.add(KEYS[k]);
                kept.put(KEYS[k], on.contains(KEYS[k]) ? "1" : "0");
            }
            final Options o = new Options(lead, on::contains);
            final String at = lead + " " + on;
            // as the broker decided it in 0.21, written out
            final boolean light = on.contains("light"), f = on.contains("fine"), hud = on.contains("hud"), low = lead.equals("low");
            check(Arrays.equals(o.plan(1280, 720), f && !light ? fine : usual[(light ? 1 : 0) + (hud ? 2 : 0)]), "plan: " + at);
            final Map<String, String> e = o.environment();
            check(e.containsKey("FG_MORE") == (on.contains("more") && f && on.contains("even") && !light && !low), "more: " + at);  // Live ignored it with low latency
            check(e.containsKey("FG_LOW_LATENCY") == low, at);
            check(e.containsKey("FG_UNEVEN") != on.contains("even") && e.containsKey("FG_KEEPBAR") != on.contains("bar"), at);
            check((o.size(1920, 1080)[0] == 1440) == on.contains("small"), "size: " + at);
            check(!(o.fine && (o.hud || o.light)) && !(o.light && (o.hud || o.more)), at);  // never two methods at once
            check(o.eases() == (on.contains("ease") && !light), "eases: " + at);  // its own switch, whatever else is chosen
            // the app leaves out what does not apply, and that changes nothing
            final String words = c.words(kept::get);
            check(same(o, read(words)), "words: " + at + " gives " + words);
            for (String k : c.muted(kept::get).keySet()) check(!words.matches("(.* )?" + k + "( .*)?"), "muted: " + at);
            // choices of the versions before give the same, and nothing hides another any more
            final Map<String, Boolean> old = new HashMap<>();
            for (String k : KEYS) old.put(k, on.contains(k));
            old.put("stable", lead.equals("3"));
            old.put("lowLatency", low);
            final Map<String, String> now = Choices.since023(old::get);
            final Set<String> after = new HashSet<>();
            for (String k : KEYS) if (c.on(k, now::get)) after.add(k);
            check(same(o, read(c.words(now::get))) && calm(after), "since 0.23: " + at + " gives " + now);
            // whatever is pressed changes the same as before, applies, and still nothing hides another
            if (calm(on)) for (String key : KEYS) for (boolean to : new boolean[]{false, true}) {
                final Map<String, String> change = c.with(key, to ? "1" : "0", kept::get);
                check(change.equals(before(key, to, on)), key + " " + to + ": " + at + " gives " + change);
                final Set<String> next = new HashSet<>(on);
                for (Map.Entry<String, String> x : change.entrySet()) if (x.getValue().equals("1")) next.add(x.getKey()); else next.remove(x.getKey());
                check(calm(next) && next.contains(key) == to, key + " " + to + ": " + at);
            }
            for (String to : new String[]{"auto", "low", "3"}) check(c.with("lead", to, kept::get).equals(to.equals(lead) ? Map.of() : Map.of("lead", to)), "lead " + to + ": " + at);
        }
        check(Choices.since023(k -> null).isEmpty(), "a new installation");
        check(Choices.since023(Map.of("fine", true)::get).equals(Map.of("fine", "1", "ease", "0")), "the new method before 0.22.2");
        System.out.println((3 << n) + " combinations of the options ok");
    }
}
