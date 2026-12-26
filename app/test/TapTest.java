package local.fg.control;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

public class TapTest {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    private static Map<String, String> start(Tap t, long now) {
        final Map<String, String> e = new HashMap<>();
        t.app = t.due("game", List.of("game"), now) ? "game" : "";
        t.started(now, e);
        return e;
    }

    public static void main(String[] args) {
        final String boot = "0f3c-1", good = "version=dev api=33 forwarding=1 good=2 pid=77 boot=" + boot;
        check(Tap.current(good, boot) && !Tap.current(good, "0f3c-12") && !Tap.current(good, "0f3c") && !Tap.current(good, "") && !Tap.current("", boot));
        check(!Tap.current(good.replace("forwarding=1", "forwarding=0"), boot));

        final Tap t = new Tap();
        check(start(t, 0).isEmpty());  // off
        check(!t.wanted(true));
        check(!t.due("other", List.of("game"), 0) && !t.due("", List.of("game"), 0));  // chosen games only
        check(start(t, 0).equals(Map.of("FG_TAP", "game")));
        t.seen = "1080x1920";  // turned pictures: at once again with their size, and that is no failure
        t.ended(Tap.OTHER_SIZE, 10);
        check(t.app.isEmpty() && start(t, 20).equals(Map.of("FG_TAP", "game", "FG_TAP_SIZE", "1080x1920")));
        t.seen = "1080x1920";  // the same once more would go round for ever
        t.ended(Tap.OTHER_SIZE, 30);
        check(!t.due("game", List.of("game"), 31) && t.due("game", List.of("game"), 20030));
        start(t, 20030);
        t.ended(4, 20040);
        check(!t.due("game", List.of("game"), 100039) && t.due("game", List.of("game"), 100040));
        start(t, 100040);
        t.ended(6, 100050);
        check(!t.due("game", List.of("game"), Long.MAX_VALUE));  // three times: enough
        t.fresh();  // another app came to the front
        check(t.due("game", List.of("game"), 100060));
        start(t, 200000);
        t.seen = "9x9; reboot";
        t.ended(Tap.OTHER_SIZE, 200001);
        check(start(t, 300000).get("FG_TAP_SIZE").equals("1080x1920"));
        check(t.wanted(false) && start(t, 300001).isEmpty() && !t.wanted(false));  // turning it off ends the one that runs
        System.out.println("low-latency mode: when it is used ok");
    }
}
