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
        // A game opened again: pictures with room for the system bars, then full ones. No failure, and none a minute later either.
        final Tap reopened = new Tap();
        reopened.wanted(true);
        for (int k = 0; k < 6; ++k) {
            final long at = 61000L * k;
            start(reopened, at);
            reopened.seen = "1025x1920";
            check(reopened.ended(Tap.OTHER_SIZE, at + 500).startsWith("again"));
            start(reopened, at + 500);
            reopened.seen = "1080x1920";
            check(reopened.ended(Tap.OTHER_SIZE, at + 1000).startsWith("again"));
            check(start(reopened, at + 1000).get("FG_TAP_SIZE").equals("1080x1920"));
        }
        // A game can alternate between two buffer sizes. Only the first three corrections are free, even across retries.
        final Tap changing = new Tap();
        changing.wanted(true);
        start(changing, 0);
        changing.seen = "1920x1080";
        check(changing.ended(Tap.OTHER_SIZE, 125).startsWith("again"));
        start(changing, 125);
        changing.seen = "1600x900";
        check(changing.ended(Tap.OTHER_SIZE, 250).startsWith("again"));
        start(changing, 250);
        changing.seen = "1920x1080";
        check(changing.ended(Tap.OTHER_SIZE, 500).startsWith("again"));
        check(start(changing, 500).get("FG_TAP_SIZE").equals("1920x1080"));
        changing.seen = "1600x900";
        check(changing.ended(Tap.OTHER_SIZE, 1000).equals("copying the screen for now"));
        check(start(changing, 20999).isEmpty());
        check(start(changing, 21000).get("FG_TAP_SIZE").equals("1600x900"));
        changing.seen = "1920x1080";
        check(changing.ended(Tap.OTHER_SIZE, 21500).equals("copying the screen for now"));
        check(start(changing, 101499).isEmpty());
        check(start(changing, 101500).get("FG_TAP_SIZE").equals("1920x1080"));
        changing.seen = "1600x900";
        check(changing.ended(Tap.OTHER_SIZE, 102000).startsWith("again"));  // more than a minute after the last free one
        start(changing, 102000);
        changing.seen = "1920x1080";
        check(changing.ended(Tap.OTHER_SIZE, 102500).startsWith("again"));
        start(changing, 102500);
        changing.seen = "1600x900";
        check(changing.ended(Tap.OTHER_SIZE, 102700).startsWith("again"));
        start(changing, 102700);
        changing.seen = "1920x1080";
        check(changing.ended(Tap.OTHER_SIZE, 103000).equals("copying the screen"));
        check(!changing.due("game", List.of("game"), Long.MAX_VALUE));

        changing.fresh();
        check(start(changing, 104000).get("FG_TAP_SIZE").equals("1920x1080"));
        changing.seen = "1600x900";
        check(changing.ended(Tap.OTHER_SIZE, 104500).startsWith("again"));
        start(changing, 104500);
        changing.seen = "1920x1080";
        // Stable for more than a minute: this is a new resize, not a continuation of the old loop.
        check(changing.ended(Tap.OTHER_SIZE, 164501).startsWith("again"));
        check(start(changing, 164501).get("FG_TAP_SIZE").equals("1920x1080"));

        // The secure-window watcher ends with 6 when a partial/missing named dump cannot prove departure.
        // The game is still in front and the start check may succeed every time: these must use the real backoff.
        final Tap uncertain = new Tap();
        uncertain.wanted(true);
        check(start(uncertain, 0).containsKey("FG_TAP"));
        check(uncertain.ended(6, 3000).equals("copying the screen for now"));
        check(start(uncertain, 22999).isEmpty());
        check(start(uncertain, 23000).containsKey("FG_TAP"));
        check(uncertain.ended(6, 26000).equals("copying the screen for now"));
        check(start(uncertain, 105999).isEmpty());
        check(start(uncertain, 106000).containsKey("FG_TAP"));
        check(uncertain.ended(6, 109000).equals("copying the screen"));
        check(!uncertain.due("game", List.of("game"), Long.MAX_VALUE));
        uncertain.fresh();
        check(start(uncertain, 110000).containsKey("FG_TAP"));  // another game, as before

        final Tap closed = new Tap();  // confirmed closing the game, however often, is no failure
        closed.wanted(true);
        for (int k = 0; k < 5; ++k) {
            check(start(closed, 1000 * k).containsKey("FG_TAP"));
            closed.ended(Tap.GONE, 1000 * k + 500);
            check(closed.app.isEmpty());
        }
        // it was the NPU: these pictures stay in use, without a wait and without a try less
        final Tap npu = new Tap();
        npu.wanted(true);
        for (int k = 0; k < 5; ++k) {
            check(npu.due("game", java.util.List.of("game"), 1000));
            npu.app = "game";
            npu.notItsFault();
            check(npu.app.isEmpty());
        }
        System.out.println("low-latency mode: when it is used ok");
    }
}
