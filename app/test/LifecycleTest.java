package local.fg.control;

public class LifecycleTest {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    static final class Display extends DisplayOverride {
        Object current = "system";
        boolean refuse, unreadable;
        int writes;

        Object get() {
            if (unreadable) throw new IllegalStateException("service unavailable");
            return current;
        }

        boolean marked(Object value) { return "ours".equals(value); }

        boolean set(Object value) {
            ++writes;
            if (refuse) return false;
            current = value;
            return true;
        }
    }

    public static void main(String[] args) throws Throwable {
        Display d = new Display();
        d.apply(d.current, "ours");
        d.refuse = true;
        try {
            d.release();
            throw new AssertionError("refusal ignored");
        } catch (IllegalStateException expected) {}
        d.refuse = false;
        d.release();
        d.release();
        check("system".equals(d.current) && d.writes == 3);

        d.unreadable = true;
        try {
            d.apply(d.current, "ours");
            throw new AssertionError("readback succeeded");
        } catch (IllegalStateException expected) {}
        d.unreadable = false;
        d.release();
        check("system".equals(d.current));

        d.apply(d.current, "ours");
        d.current = "new policy";
        d.release();
        check("new policy".equals(d.current));

        ChildSlot<Object> slot = new ChildSlot<>();
        Object a = new Object(), b = new Object();
        slot.started(a);
        check(slot.stop() == a && slot.active == null && !slot.available());
        check(slot.stop() == null && !slot.stopped(b) && !slot.available());
        try {
            slot.started(b);
            throw new AssertionError("overlapping children");
        } catch (IllegalStateException expected) {}
        check(slot.stopped(a) && slot.available());
        slot.started(b);
        check(!slot.stopped(a) && slot.active == b);
        check(slot.stop() == b && slot.stopped(b) && slot.available());
        System.out.println("display restore and child transitions ok");
    }
}
