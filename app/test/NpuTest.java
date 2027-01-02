package local.fg.control;

/** When the NPU is used, and that whatever happens to it ends with the GPU. */
public class NpuTest {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    private static boolean run(Npu n, long at, int exit, long end) {
        check(n.start(true, at));
        n.said("on");
        final String was = n.said();
        n.stopped();
        return n.failed(was, exit, end);
    }

    public static void main(String[] args) {
        check(Npu.unfit(1920, 1080, 1920, 1080, 1, 35, true).isEmpty() && Npu.unfit(1080, 1920, 1920, 1080, 1, 36, true).isEmpty());
        check(Npu.unfit(1873, 1054, 1920, 1080, 1, 35, true).isEmpty() && Npu.unfit(1440, 1080, 1920, 1080, 1, 35, true).isEmpty() && Npu.unfit(720, 1280, 1920, 1080, 3, 35, true).isEmpty());
        check(Npu.unfit(480, 270, 1920, 1080, 1, 35, true).equals("size") && Npu.unfit(5120, 2880, 1920, 1080, 1, 35, true).equals("size"));
        check(Npu.unfit(2560, 1600, 2560, 1600, 1, 36, true).isEmpty() && Npu.unfit(2400, 1080, 2400, 1080, 3, 34, true).isEmpty());  // a tablet, a phone
        check(Npu.unfit(1920, 1080, 1920, 1080, 1, 32, true).equals("device") && Npu.unfit(1920, 1080, 1920, 1080, 1, 35, false).equals("device"));
        check(Npu.unfit(1280, 960, 1280, 960, 1, 33, true).isEmpty() && Npu.unfit(960, 1280, 1280, 960, 3, 33, true).isEmpty());
        check(Npu.unfit(1920, 1080, 1920, 1080, 0, 35, true).equals("device") && Npu.unfit(1920, 1080, 1920, 1080, 3, 35, true).isEmpty());
        // upright
        check(Npu.unfit(1080, 1920, 1080, 1920, 0, 35, true).isEmpty() && Npu.unfit(1600, 2560, 1600, 2560, 2, 36, true).isEmpty() && Npu.unfit(960, 1280, 960, 1280, 0, 33, true).isEmpty());
        check(Npu.unfit(1080, 1920, 1080, 1920, 1, 35, true).equals("device") && Npu.unfit(1280, 720, 1080, 1920, 0, 35, true).equals("size"));
        check(java.util.Arrays.equals(Npu.work(2560, 1600), new int[]{1920, 1080}) && java.util.Arrays.equals(Npu.work(1600, 2560), new int[]{1080, 1920})
                && java.util.Arrays.equals(Npu.work(1280, 960), new int[]{1280, 960}) && java.util.Arrays.equals(Npu.work(2208, 1840), new int[]{1280, 960}));

        final Npu n = new Npu();
        check(!n.start(true, 0) && n.note() == null);
        n.wanted(true, true);
        check(n.start(false, 0));  // a mirror of the screen, too
        n.said("on");
        check(!n.failed("on", 2, 10) && n.failed("on", 134, 10));
        n.wanted(true, true);
        check(n.start(true, 0));
        n.said("size");
        check(!n.running() && n.note().contains("크기나 방향") && !n.failed("size", 134, 10));  // that was the GPU
        for (int exit : new int[]{4, 5, 6, 7}) check(!run(n, 0, exit, 1000));  // the app's pictures, nothing to do with the NPU
        check(run(n, 0, 21, 1000) && !n.start(true, 1000) && n.note().startsWith("!"));  // no answer: the GPU, for this game
        n.fresh();
        check(run(n, 2000, 137, 3000));  // killed
        n.fresh();
        check(run(n, 4000, 134, 5000));
        n.fresh();
        check(!n.start(true, 6000) && n.note().contains("껐다가"));  // three times: until it is turned on again
        n.wanted(true, false);  // a connection that came back is not the user
        check(!n.start(true, 6000));
        n.wanted(true, true);
        check(n.start(true, 7000));
        check(run(n, 7000, 21, 8000));
        n.fresh();
        check(run(n, 9000, 21, 10000));
        n.fresh();
        check(run(n, 11000, 21, 11000 + 600001));  // went well for ten minutes: counts from the start
        n.fresh();
        check(n.start(true, 700000));
        n.wanted(false, true);
        check(!n.start(true, 700001) && n.note() == null);

        n.wanted(true, true);
        check(run(n, 800000, 24, 800100));  // no such NPU: not again, and another game changes nothing
        n.fresh();
        check(!n.start(true, 800200) && n.note().contains("이 기기"));
        System.out.println("interpolation on the NPU: when it is used ok");
    }
}
