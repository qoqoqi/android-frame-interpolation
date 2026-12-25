package local.fg.control;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.function.Function;

/**
 * What an engine can be told, as it says itself (../../live/engine.txt, or the one in a trial engine): the switches with their
 * words, where they stand, what they are at first, and which go together. The app draws them, keeps what the user chose and hands
 * on what applies, without knowing what any of them means. So an engine can bring new ones, and no new app is needed for them.
 *
 * A choice is kept as text: "1" or "0" for a switch, the name of the option for one of several. Lines of a kind this app does not
 * know are left out, so that newer engines may say more. No Android here: ChoicesTest.
 */
final class Choices {
    /** A heading, a switch, or one of several with its options. */
    static final class Item {
        final String page, key, korean, english, aboutKorean, aboutEnglish, first;
        final List<Item> options = new ArrayList<>();  // of a choice; `key` is then the value

        private Item(String page, String key, String first, String... words) {
            this.page = page;
            this.key = key;
            this.first = first;
            korean = words[0];
            english = words[1];
            aboutKorean = words[2];
            aboutEnglish = words[3];
        }

        boolean heading() {
            return key.isEmpty();
        }

        boolean several() {
            return !options.isEmpty();
        }
    }

    final List<Item> items = new ArrayList<>();
    private final Map<String, Item> known = new LinkedHashMap<>();
    private final Map<String, Set<String>> needs = new HashMap<>(), never = new HashMap<>(), mutes = new LinkedHashMap<>();

    /** Throws IllegalArgumentException with the line that is wrong. */
    static Choices parse(String text) {
        final Choices c = new Choices();
        for (String l : text.split("\n")) {
            l = l.trim();
            final int s = l.indexOf(' ');
            if (s < 0 || l.startsWith("#")) continue;
            try {
                c.line(l.substring(0, s), l.substring(s + 1));
            } catch (RuntimeException e) {
                throw new IllegalArgumentException(l.length() > 60 ? l.substring(0, 60) : l);
            }
        }
        for (Item i : c.known.values()) if (i.page.isEmpty() || i.first.isEmpty() || !c.fits(i, i.first)) throw new IllegalArgumentException(i.key);
        return c;
    }

    private void line(String kind, String rest) {
        final String[] x = rest.split("\\|", -1), w = rest.split(" ");
        switch (kind) {
            case "section":
                add(new Item(x[0], "", "", x[1], x[2], "", ""));
                break;
            case "switch":
                add(new Item(x[1], x[0], x[2], x[3], x[4], x[5], x[6]));
                break;
            case "choice":
                add(new Item(x[1], x[0], x[2], "", "", "", ""));
                break;
            case "option":
                if (!x[1].matches("[A-Za-z0-9_]{1,40}") || x[2].isEmpty() || x[3].isEmpty()) throw new IllegalArgumentException();
                known.get(x[0]).options.add(new Item("", x[1], "", x[2], x[3], x[4], x[5]));
                break;
            case "needs":
                for (int i = 1; i < w.length; ++i) needs.computeIfAbsent(has(w[0]), k -> new LinkedHashSet<>()).add(has(w[i]));
                break;
            case "never":
                for (String a : w) for (String b : w) if (!a.equals(b)) never.computeIfAbsent(has(a), k -> new LinkedHashSet<>()).add(has(b));
                break;
            case "mutes":
                has(w[0].split("=")[0]);
                for (int i = 1; i < w.length; ++i) mutes.computeIfAbsent(w[0], k -> new LinkedHashSet<>()).add(has(w[i]));
                break;
            default:
        }
    }

    private void add(Item i) {
        if (!i.heading() && (!i.key.matches("[A-Za-z0-9_]{1,40}") || known.put(i.key, i) != null)) throw new IllegalArgumentException();
        items.add(i);
    }

    private String has(String key) {
        if (!known.containsKey(key)) throw new IllegalArgumentException();
        return key;
    }

    private boolean fits(Item i, String value) {
        if (!i.several()) return "1".equals(value) || "0".equals(value);
        for (Item o : i.options) if (o.key.equals(value)) return true;
        return false;
    }

    Set<String> keys() {
        return Collections.unmodifiableSet(known.keySet());
    }

    Item item(String key) {
        return known.get(key);
    }

    /** What is chosen, from what was kept: what this engine does not know is as at first. */
    String value(String key, Function<String, String> kept) {
        final Item i = known.get(key);
        final String v = kept.apply(key);
        return fits(i, v) ? v : i.first;
    }

    boolean on(String key, Function<String, String> kept) {
        return value(key, kept).equals("1");
    }

    /** What changes when the user changes a choice: itself, and those that cannot be with it or not without it. */
    Map<String, String> with(String key, String value, Function<String, String> kept) {
        final Map<String, String> now = new TreeMap<>(), was = new HashMap<>();
        for (String k : known.keySet()) was.put(k, value(k, kept));
        now.putAll(was);
        turn(key, value, now);
        now.entrySet().removeIf(e -> e.getValue().equals(was.get(e.getKey())));
        return now;
    }

    private void turn(String key, String value, Map<String, String> now) {
        if (value.equals(now.put(key, value)) || known.get(key).several()) return;
        if (value.equals("1")) {
            for (String n : needs.getOrDefault(key, Set.of())) turn(n, "1", now);
            for (String n : never.getOrDefault(key, Set.of())) turn(n, "0", now);
        } else for (Map.Entry<String, Set<String>> e : needs.entrySet()) if (e.getValue().contains(key)) turn(e.getKey(), "0", now);
    }

    /** The choices that do nothing at the moment, and which other one is the reason. */
    Map<String, Item> muted(Function<String, String> kept) {
        final Map<String, Item> m = new LinkedHashMap<>();
        for (Map.Entry<String, Set<String>> e : mutes.entrySet()) {
            final String[] x = e.getKey().split("=");
            final Item by = known.get(x[0]);
            if (!value(x[0], kept).equals(x.length > 1 ? x[1] : "1")) continue;
            Item said = by;
            for (Item o : by.options) if (o.key.equals(x[1])) said = o;
            for (String k : e.getValue()) m.putIfAbsent(k, said);
        }
        return m;
    }

    /** What applies, for the engine: the switches that are on and `key=value` for the others, with a space between them. */
    String words(Function<String, String> kept) {
        final StringBuilder b = new StringBuilder();
        final Set<String> off = muted(kept).keySet();
        for (Item i : known.values()) {
            final String v = value(i.key, kept);
            if (off.contains(i.key) || !i.several() && v.equals("0")) continue;
            b.append(b.length() == 0 ? "" : " ").append(i.key).append(i.several() ? "=" + v : "");
        }
        return b.toString();
    }

    /** What the versions up to 0.23 kept, in the way of this one. `was` gives null for what the user never changed. */
    static Map<String, String> since023(Function<String, Boolean> was) {
        final Map<String, String> now = new TreeMap<>();
        for (String k : new String[]{"light", "small", "fine", "hud", "more", "even", "bar", "ease"}) if (was.apply(k) != null) now.put(k, was.apply(k) ? "1" : "0");
        final boolean fine = "1".equals(now.get("fine"));
        // up to 0.21 some hid others: keep the ones that had an effect
        if (fine) now.replace("hud", "0");
        if (!fine || "0".equals(now.get("even"))) now.replace("more", "0");
        // a switch since 0.22.2, on as it always was, but off for who had already chosen what it takes away
        if (!now.containsKey("ease") && (fine || "1".equals(now.get("hud")))) now.put("ease", "0");
        if (Boolean.TRUE.equals(was.apply("stable"))) now.put("lead", "3");
        else if (Boolean.TRUE.equals(was.apply("lowLatency"))) now.put("lead", "low");
        return now;
    }

    private Choices() {
    }
}
