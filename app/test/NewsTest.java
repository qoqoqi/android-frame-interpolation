package local.fg.control;

import java.util.Collections;
import java.util.Set;

/** What the list of updates offers, and to whom. */
public class NewsTest {
    private static void is(Object got, Object want) {
        if (got == null ? want != null : !got.equals(want)) throw new AssertionError(got + " instead of " + want);
    }

    private static int above(News n, int number, boolean trials, Integer... not) {
        final News.Engine e = n.above(number, trials, Set.of(not));
        return e == null ? 0 : e.number;
    }

    public static void main(String[] a) {
        final String list = News.HEAD + "\n# written by app/updates.py\napp general 0.24\napp ayn 0.2\nsomething for a later app\n"
                + "engine general 2 12 final 어두운 화면 수정|Dark screen fix\nengine general 2 13 trial 새 탐색|New search\nengine general 3 15 final 새 앱용|For a new app\n"
                + "engine ayn 2 14 final 저지연|Low latency\nengine general 2 x final a|b\nengine general 2 16 maybe a|b\nengine general 2 9999999 final a|b\napp general 9.9-rc1\napp general\n";
        final News n = News.read(list, "general", "general", 2), test = News.read(list.replace("\n", "\r\n"), "beta", "general", 2), ayn = News.read(list, "ayn", "ayn", 2);
        is(n.app, "0.24");
        is(test.app, "");
        is(ayn.app, "0.2");
        is(n.engines.size(), 2);
        is(above(n, 1, false), 12);
        is(above(n, 1, true), 13);
        is(above(n, 12, false), 0);
        is(above(n, 12, true), 13);
        is(above(n, 13, true), 0);
        is(above(n, 1, true, 13), 12);  // one that kept stopping is passed over
        is(above(n, 1, true, 0, 12, 13), 0);
        is(above(test, 1, false), 12);
        is(above(ayn, 1, true), 14);
        is(above(News.read(list, "general", "general", 3), 1, false), 15);
        is(above(News.read(list, "general", "general", 1), 0, true), 0);
        final News.Engine e = n.above(1, false, Collections.emptySet());
        is(e.korean + "/" + e.english, "어두운 화면 수정/Dark screen fix");
        is(n.settled(12), true);
        is(n.settled(13), false);
        is(n.settled(14), false);
        is(n.about(13).trial, true);
        is(n.about(14), null);
        for (String s : new String[]{"", "<!DOCTYPE html>", "\n" + list, News.HEAD + "0\napp general 1.0", "Not Found"}) is(News.read(s, "general", "general", 2), null);
        is(News.read(News.HEAD, "general", "general", 2).app, "");
        is(News.newer("0.10", "0.9"), true);
        is(News.newer("0.9", "0.10"), false);
        is(News.newer("0.11", "0.11"), false);
        is(News.newer("0.11.1", "0.11"), true);
        is(News.newer("0.11", "0.11.0"), false);
        is(News.newer("1.0", "0.99"), true);
        is(News.newer("0.18.5.1", "0.18.5"), true);
        is(News.newer("0.18.6", "0.18.5.1"), true);
        if (a.length > 0) {  // what app/updates.py wrote
            final String[] w = a[1].split(",");
            try {
                final News t = News.read(new String(java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(a[0])), "UTF-8"), "general", "general", Integer.parseInt(w[0]));
                is(t.app + "," + above(t, 0, false) + "," + above(t, 0, true), a[1].substring(w[0].length() + 1));
            } catch (java.io.IOException x) {
                throw new AssertionError(x);
            }
        }
        System.out.println("list of updates ok");
    }
}
