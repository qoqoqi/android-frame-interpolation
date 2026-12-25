package local.fg.control;

import java.util.ArrayList;
import java.util.List;

public class GameRateTest {
    static final List<String> SENT = new ArrayList<>();
    static String kept = "";
    static boolean broken;

    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what + ": " + SENT + ", kept '" + kept + "'");
    }

    static GameRate fresh() {
        SENT.clear();
        kept = "";
        return new GameRate() {
            @Override boolean send(String app, int rate) {
                SENT.add(app + rate);
                if (broken) throw new IllegalStateException("refused");
                return true;
            }

            @Override void keep(String app) {
                kept = app;
            }
        };
    }

    public static void main(String[] x) throws Throwable {
        GameRate g = fresh();
        check(!g.want("", true, 1000) && SENT.isEmpty(), "nothing in front, nothing asked");
        g.release();
        check(SENT.isEmpty(), "nothing to take back");
        check(g.want("a", false, 2000) && g.taken && SENT.equals(List.of("a3")) && kept.equals("a"), "asked once");
        for (int k = 3; k < 60; ++k) check(!g.want("a", false, k * 1000), "not again while it holds");
        check(g.want("a", true, 60000) && !g.want("a", true, 61000) && !g.want("a", true, 69999) && g.want("a", true, 70000), "again every ten seconds while low");
        SENT.clear();
        check(g.want("b", false, 71000) && SENT.equals(List.of("a0", "b3")) && kept.equals("b"), "another app: the first is taken back");
        SENT.clear();
        g.want("", false, 72000);
        g.want("", false, 73000);
        check(SENT.equals(List.of("b0")) && kept.isEmpty(), "taken back once at the end");

        g = fresh();
        broken = true;
        try {
            g.want("a", false, 1000);
            check(false, "a refusal is passed on");
        } catch (IllegalStateException e) {
        }
        broken = false;
        g.release();
        check(SENT.equals(List.of("a3", "a0")), "taken back even if the answer failed");

        g = fresh();
        g.takeOver("left");
        check(SENT.equals(List.of("left0")), "what an ended process left is taken back");
        System.out.println("GameRateTest ok");
    }
}
