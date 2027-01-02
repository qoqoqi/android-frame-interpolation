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
    private static final String[] KEYS = {"small", "more", "even", "bar", "sharp", "dense"};
    private static final Set<String> LATER = Set.of("sharp", "dense");  // 0.23 did not have them

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    /** The rules of engine.txt, written out. */
    private static Map<String, String> before(String key, boolean on, Set<String> now) {
        final Map<String, Boolean> e = new TreeMap<>();
        e.put(key, on);
        final Map<String, String> r = new TreeMap<>();
        for (Map.Entry<String, Boolean> x : e.entrySet()) if (now.contains(x.getKey()) != x.getValue()) r.put(x.getKey(), x.getValue() ? "1" : "0");
        return r;
    }

    private static boolean same(Options a, Options b) {
        return a.lead.equals(b.lead) && a.environment().equals(b.environment()) && Arrays.equals(a.size(1920, 1080), b.size(1920, 1080)) && Arrays.equals(a.plan(1280, 720), b.plan(1280, 720));
    }

    /** As Engine reads it. */
    private static Options read(String words) {
        final Set<String> on = new HashSet<>(Arrays.asList(words.split(" ")));
        String lead = "auto", more = "0";
        for (String w : on) if (w.startsWith("lead=")) lead = w.substring(5); else if (w.startsWith("more=")) more = w.substring(5);
        return new Options(lead, more, on::contains);
    }

    public static void main(String[] args) throws Exception {
        final String text = new String(Files.readAllBytes(Paths.get(args[0])), StandardCharsets.UTF_8);
        final Choices c = Choices.parse(text);
        for (String l : text.split("\n")) check(l.matches("(#|section |switch |choice |option |needs |never |mutes |only |ask |number |for ).*"), "an unknown line: " + l);
        for (Choices.Item i : c.items) {
            check(i.page.equals("picture") || i.page.equals("lab") || i.page.equals("play"), "page: " + i.page);
            for (Choices.Item w : i.several() ? i.options : java.util.List.of(i)) for (String[] x : new String[][]{{w.korean, w.english}, {w.aboutKorean, w.aboutEnglish}})
                check(w.heading() && x == null || x[0].isEmpty() && x[1].isEmpty() && w.heading() || x[0].matches("(?s).*[가-힣].*") && !x[1].isEmpty() && !x[1].matches("(?s).*[가-힣].*"), "words: " + w.key + " " + x[0]);
        }
        final Set<String> all = new HashSet<>(Arrays.asList(KEYS));
        all.add("lead");
        final Set<String> screen = Set.of("hold", "tap", "npu");  // for Features, not for the picture
        all.addAll(screen);
        check(c.keys().equals(all), "Options and engine.txt know different choices: " + c.keys());
        for (String k : c.keys()) check(c.item(k).first.equals(k.equals("lead") ? "auto" : k.equals("even") || k.equals("bar") || k.equals("hold") ? "1" : "0"), "first: " + k);
        c.here("OnePlus", "CQ8725S", "PServerBinder"::equals);
        check(c.offered(c.item("npu")), "the NPU everywhere: the engine finds out itself");
        c.here(" Moorechip ", "CQ7790S", "PServerBinder"::equals);
        c.here("Moorechip", "QCS8550", "PServerBinder"::equals);
        c.here("AYN", "CQ8725S", "PServerBinder"::equals);
        check(c.with("npu", "1", k -> null).equals(Map.of("npu", "1")) && c.with("tap", "0", Map.of("npu", "1", "tap", "1")::get).equals(Map.of("tap", "0")), "the NPU without the tap");
        c.here("ayn", "SM8550", "PServerBinder"::equals);
        check(c.offered(c.item("npu")) && c.offered(c.item("tap")), "another chip");
        check(c.item("tap").ask != null, "the low-latency mode on its devices");
        c.here("AYN", "CQ8725S", s -> false);
        check(!c.offered(c.item("tap")), "without the root service");
        c.here("OnePlus", "CQ8725S", s -> true);
        check(!c.offered(c.item("tap")), "on another maker's device");
        final Choices maker = Choices.parse("switch a|lab|0|가|A||\nonly a maker oppo oneplus realme\nswitch b|lab|0|나|B||\nswitch c|lab|0|다|C||\nnever b c\n");
        maker.here("Retroid", "CQ8725S", s -> false);
        check(!maker.offered(maker.item("a")) && !maker.words(k -> "1").contains("a"), "offered on another device");
        maker.here("OnePlus", "CQ8725S", s -> false);
        check(maker.offered(maker.item("a")) && maker.words(k -> "1").contains("a"), "not offered");
        check(maker.with("b", "1", Map.of("c", "1")::get).equals(Map.of("b", "1", "c", "0")), "never both");
        final Choices some = Choices.parse("switch a|lab|0|가|A||\nswitch b|lab|0|나|B||\nswitch c|lab|0|다|C||\nonly a maker ayn\nonly a service S\nonly b weather rain\nask c|제목|Title|글\\n줄|Text|켜기|On\n");
        some.here("AYN", "CQ8725S", "S"::equals);
        check(some.offered(some.item("a")) && !some.offered(some.item("b")) && some.offered(some.item("c")) && some.item("c").ask[2].equals("글\n줄"), "only and ask");
        some.here("AYN", "CQ8725S", s -> false);
        check(!some.offered(some.item("a")), "without the service");
        check(c.words(k -> null).equals("hold lead=auto even bar more=0") && c.words(k -> "nonsense").equals(c.words(k -> null)), "at first: " + c.words(k -> null));

        final int n = KEYS.length;
        final byte[] fine = Plan.fine(1280, 720), dense = Plan.fine(1280, 720, true), large = Plan.fine(1920, 1080);
        check(!Arrays.equals(fine, dense), "dense does nothing");
        for (String lead : new String[]{"auto", "low", "3"}) for (int mask = 0; mask < 1 << n; ++mask) {
            final Set<String> on = new HashSet<>();
            final Map<String, String> kept = new HashMap<>(Map.of("lead", lead));
            for (int k = 0; k < n; ++k) {
                if ((mask >> k & 1) != 0) on.add(KEYS[k]);
                kept.put(KEYS[k], on.contains(KEYS[k]) ? "1" : "0");
            }
            final Options o = new Options(lead, on.contains("more") ? "1" : "0", on::contains);
            final String at = lead + " " + on;
            final boolean low = lead.equals("low");
            check(Arrays.equals(o.plan(1280, 720), on.contains("dense") ? dense : fine) && Arrays.equals(o.plan(1920, 1080), large), "plan: " + at);
            final Map<String, String> e = o.environment();
            check(java.util.Objects.equals(e.get("FG_GOAL"), on.contains("more") && !low ? "120" : null), "goal: " + at);
            final Map<String, String> sixty = new HashMap<>(kept);
            sixty.put("more", "60");
            check(java.util.Objects.equals(read(c.words(sixty::get)).environment().get("FG_GOAL"), low ? null : "60"), "60: " + at);
            check(e.containsKey("FG_LOW_LATENCY") == low && e.containsKey("FG_SHARP") == on.contains("sharp"), at);
            check(e.containsKey("FG_UNEVEN") != on.contains("even") && e.containsKey("FG_KEEPBAR") != on.contains("bar"), at);
            check((o.size(1920, 1080)[0] == 1440) == on.contains("small"), "size: " + at);
            // the app leaves out what does not apply, and that changes nothing
            final String words = c.words(kept::get);
            check(same(o, read(words)), "words: " + at + " gives " + words);
            for (String k : c.muted(kept::get).keySet()) check(!words.matches("(.* )?" + k + "( .*)?"), "muted: " + at);
            // choices of the versions before give the same, and nothing hides another any more
            final Map<String, Boolean> old = new HashMap<>();
            for (String k : KEYS) if (!LATER.contains(k)) old.put(k, on.contains(k));
            old.put("stable", lead.equals("3"));
            old.put("lowLatency", low);
            old.put("fine", true);
            final Map<String, String> now = Choices.since023(old::get);
            // (without Even spacing the switch did nothing then)
            check(same(new Options(lead, on.contains("more") && on.contains("even") ? "1" : "0", k -> on.contains(k) && !LATER.contains(k)), read(c.words(now::get))), "since 0.23: " + at + " gives " + now);
            // whatever is pressed changes the same as before, applies, and still nothing hides another
            for (String key : KEYS) for (boolean to : new boolean[]{false, true}) {
                final Map<String, String> change = c.with(key, to ? "1" : "0", kept::get);
                check(change.equals(before(key, to, on)), key + " " + to + ": " + at + " gives " + change);
            }
            for (String to : new String[]{"auto", "low", "3"}) check(c.with("lead", to, kept::get).equals(to.equals(lead) ? Map.of() : Map.of("lead", to)), "lead " + to + ": " + at);
        }
        check(Choices.since023(k -> null).isEmpty(), "a new installation");
        check(Choices.since023(Map.of("more", true, "even", true, "light", true, "hud", true)::get).equals(Map.of("more", "0", "even", "1")), "more pictures without the new method did nothing");
        System.out.println((3 << n) + " combinations of the options ok");
    }
}
