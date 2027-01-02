package local.fg.control;

/**
 * The interpolation on the NPU (../../npu, docs/NPU.md): where it fits, and when to go back to the GPU.
 * This is the broker's side, on its main thread; unfit() is also asked by Live, which knows the sizes. No Android here: NpuTest.
 */
public final class Npu {
    private static final int TRIES = 3;
    private static final long WELL = 600000;  // ran this long: what went wrong before is forgotten

    private static final String DEVICE = "이 기기에서는 쓸 수 없어 GPU로 보간합니다. 스냅드래곤 8 Gen 2 이후의 NPU가 필요합니다.|Does not work on this device, so the GPU is used. It needs the NPU of a Snapdragon 8 Gen 2 or later.";
    private static final int NEVER = 24;  // how the engine ends where there is no such NPU (npu.cpp)

    private boolean wanted, asked;
    private boolean tapped;  // with the app's own pictures (Tap), not a mirror
    private boolean never;   // not on this device
    private boolean here;    // failed with the app in front
    private int fails;       // since the user turned it on
    private long since;
    /** What Live said: on, or why not. "" while nothing runs. */
    private String said = "";

    /** What the NPU works at for a screen of this shape: 1920x1080, or 1280x960 for one nearer to 4:3. Upright for an upright screen. */
    public static int[] work(int across, int down) {
        final int longer = Math.max(across, down), shorter = Math.min(across, down);
        final int[] a = longer * 2 < shorter * 3 ? new int[]{1280, 960} : new int[]{1920, 1080};
        return across < down ? new int[]{a[1], a[0]} : a;
    }

    /** Why Live cannot use it, or "". `w`, `h`: the plan's size, that of the pictures. `across`, `down`: the screen as it stands now, `rotation` quarters
     * from how the panel is built. That has to be upright, as on phones and all devices we have: no other has been tried. */
    public static String unfit(int w, int h, int across, int down, int rotation, int sdk, boolean files) {
        final boolean upright = across < down;
        if (sdk < 33 || !files || upright == (rotation % 2 == 1)) return "device";  // the oldest it was tried on
        // The pictures are brought to that size on their way to the NPU. Much smaller or larger ones have not been tried.
        final int[] to = work(across, down);
        final int longer = Math.max(w, h), shorter = Math.min(w, h), most = Math.max(to[0], to[1]), least = Math.min(to[0], to[1]);
        // a game may draw lying down the way the panel does; one that draws lying pictures on an upright screen shows them in a part of it
        return !(upright && w > h) && longer * 3 >= most && shorter * 3 >= least && longer <= most * 2 && shorter <= least * 2 ? "" : "size";
    }

    /** The user's choice. `pressed`: just now, which gives it its tries back. */
    void wanted(boolean on, boolean pressed) {
        wanted = on;
        if (!on || pressed) {
            fails = 0;
            here = never = false;
        }
    }

    /** Another app is in front. */
    void fresh() {
        here = false;
    }

    /** An interpolation starts, with the app's own pictures or without. True: on the NPU, if Live finds that it fits. */
    boolean start(boolean tapped, long now) {
        since = now;
        said = "";
        this.tapped = tapped;
        return asked = wanted && !never && !here && fails < TRIES;
    }

    /** "tell npu ..." */
    void said(String what) {
        said = what;
    }

    /** It is over, asked to or not. */
    void stopped() {
        said = "";
    }

    /** An interpolation ended by itself. True: because of the NPU, and the next one is for the GPU. 4 to 7 are about the app's pictures (Live). */
    boolean failed(String was, int exit, long now) {
        if (!asked || !was.equals("on") || exit == 2 || tapped && exit >= 4 && exit <= 7) return false;  // 2: the screen has another shape by now
        if (exit == NEVER) return never = true;
        if (now - since > WELL) fails = 0;
        ++fails;
        here = true;
        return true;
    }

    String said() {
        return said;
    }

    boolean running() {
        return said.equals("on");
    }

    /** What stands under the switch: Korean, "|", English. Or null. */
    String note() {
        if (!wanted) return null;
        if (never) return DEVICE;
        if (fails >= TRIES) return "!NPU가 여러 번 멈춰 GPU로 보간합니다. 다시 해 보려면 껐다가 켜세요.|The NPU stopped several times, so the GPU is used. To try again, turn this off and on.";
        if (here) return "!NPU가 멈춰 이 게임은 GPU로 보간합니다. 다음에 게임을 열 때 다시 해 봅니다.|The NPU stopped, so the GPU is used for this game. It is tried again the next time a game is opened.";
        switch (said) {
            case "on": return "NPU로 보간하고 있습니다.|Interpolating on the NPU.";
            case "goal": return "'목표 프레임'이 '두 배로'일 때만 씁니다. 지금은 GPU로 보간합니다.|Used only while 'Target frame rate' is 'Double'. The GPU is used now.";
            case "size": return "이 게임의 그림 크기나 방향에는 쓸 수 없어 GPU로 보간합니다.|Does not work with the size or the direction of this game's pictures, so the GPU is used.";
            case "device": return DEVICE;
            default: return null;
        }
    }
}
