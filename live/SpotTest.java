/** Lines as a Retroid Pocket Nova (Android 13) and a Duo (Android 16) print them. */
public class SpotTest {
    static final String OLD = "* Layer 0xb4 (SurfaceView[a.game/a.game.Main](BLAST)#122)\n      isSecure=false\n      geomBufferSize=[0 0 1280 912] geomContentCrop=[0 0 1280 912] geomBufferTransform=0 \n"
            + "* Layer 0xb5 (a.game/a.game.Main#119)\n      geomBufferSize=[0 0 1280 960]\n   2 Layers\n"
            + "  - Output Layer 0xb4(SurfaceView[a.game/a.game.Main](BLAST)#122)\n        Region visibleRegion (count=1)\n"
            + "      forceClientComposition=false displayFrame=[10 24 1290 936] sourceCrop=[0.000000 0.000000 1280.000000 912.000000] bufferTransform=0 (0) dataspace=UNKNOWN\n"
            + "  - Output Layer 0xb5(a.game/a.game.Main#119)\n      displayFrame=[0 0 1280 960] sourceCrop=[0.0 0.0 1280.0 960.0] bufferTransform=0 (0)\n";
    static final String NEW = "Display 0\nComposition list (bottom to top)\nLayerStack=2\n  Layer [9] c4 SurfaceView[a.game/a.game.Main](BLAST)#9\n    visible reason= buffer=7 frame=1\n    bounds={0,0,1,1}\n"
            + "LayerStack=0\n  Layer [206] Background for c4 SurfaceView[a.game/a.game.Main]#206\n    visible reason= color{< 0, 0, 0, 1 >}\n    bounds={0,0,1080,1920}\n"
            + "  Layer [205] c4 SurfaceView[a.game/a.game.Main](BLAST)#205\n    visible reason= buffer=129832566390792 frame=168 contentDirty\n    bounds={0,0,1080,1920} toDisplayTransform={tx=12 ty=0 scale x=1.125 y=1.125 }\n";
    static final String WINDOWS = "  Window #0 Window{1 u0 Bar}:\n      fl=NOT_FOCUSABLE SECURE\n  Window #1 Window{2 u0 a.game/a.game.Main}:\n      fl=KEEP_SCREEN_ON FULLSCREEN\n      pfl=USE_BLAST\n";

    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    static void refused(Runnable r, String what) {
        try {
            r.run();
        } catch (IllegalStateException e) {
            return;
        }
        throw new AssertionError(what);
    }

    static void unknown(String windows, String pkg) {
        try {
            Spot.noSecureWindow(windows, pkg);
        } catch (Spot.Gone e) {
            throw new AssertionError("unreadable output is not an app departure", e);
        } catch (IllegalStateException e) {
            return;
        }
        throw new AssertionError("unreadable output was accepted");
    }

    public static void main(String[] a) {
        Spot s = Spot.find(OLD, "a.game");
        check(s.x == 10 && s.y == 24 && s.across == 1 && s.down == 1 && s.buffer == 0 && s.layer == (1280 << 16 | 912), "Android 13");
        final String covered = OLD.substring(0, OLD.indexOf("  - Output Layer")).replace("1280 912", "-1 -1")
                + "+ ContainerLayer (SurfaceView[a.game/a.game.Main]#121) uid=1\n      activeBuffer=[   0x   0:   0,Unknown/None]\n"
                + "+ BufferStateLayer (SurfaceView[a.game/a.game.Main](BLAST)#122) uid=1\n      activeBuffer=[1280x 912:268437760,RGBA_8888], tr=\n"
                + "+ BufferStateLayer (a.game/a.game.Main#119) uid=1\n      activeBuffer=[1280x 960:268437760,RGBA_8888], tr=\n";
        check(!Spot.moved(covered, "a.game", (b, n) -> n == (1280 << 16 | 912)) && Spot.moved(covered, "a.game", (b, n) -> n == (1280 << 16 | 960)), "covered by us, Android 13: another size");
        s = Spot.under(covered.replace("      isSecure=false\n", "      isSecure=false geomLayerTransform (ROT_0) (SCALE TRANSLATE)\n    1.4988  0.0000  20.9550\n    0.0000  1.4979  122.6732\n    0.0000  0.0000  1.0000\n"), "a.game");
        check(s.x == 20.955f && s.y == 122.6732f && s.across == 1.4988f && s.down == 1.4979f, "the place of a covered one");
        s = Spot.under(covered.replace("      isSecure=false\n", "      isSecure=false geomLayerTransform (ROT_0) (IDENTITY)\n\n"), "a.game");
        check(s.x == 0 && s.y == 0 && s.across == 1, "covered, in the corner");
        check(Spot.under(OLD, "a.game").x == 10 && Spot.under(NEW, "a.game").x == 12, "shown: as before");
        refused(() -> Spot.moved(covered, "b.game", (b, n) -> false), "no layer of it");
        check(!Spot.moved(NEW, "a.game", (b, n) -> b == 129832566390792L) && Spot.moved(NEW, "a.game", (b, n) -> b == 7), "Android 16: another buffer");
        refused(() -> Spot.find(OLD.replace("bufferTransform=0", "bufferTransform=4"), "a.game"), "turned");
        refused(() -> Spot.find(OLD, "a.gam"), "another app");
        s = Spot.find(NEW, "a.game");
        check(s.x == 12 && s.y == 0 && s.across == 1.125f && s.down == 1.125f && s.buffer == 129832566390792L && s.layer == 0, "Android 16");
        refused(() -> Spot.find(NEW.replace("y=1.125", "y=1.125 ROT_90"), "a.game"), "turned, Android 16");
        refused(() -> Spot.find(NEW.replace("buffer=129832566390792", "nothing"), "a.game"), "only the other screen");
        final String nat = NEW.replace("SurfaceView[a.game/a.game.Main](BLAST)", "a.game/android.app.NativeActivity");
        check(Spot.find(nat, "a.game").buffer == 129832566390792L, "a NativeActivity draws into its window");
        refused(() -> Spot.find(nat, "b.a.game"), "another app's NativeActivity");
        refused(() -> Spot.find(nat.replace("android.app.NativeActivity", "a.game.Main"), "a.game"), "an ordinary window is no game");
        check(Spot.noSecureWindow(WINDOWS, "a.game"), "the secure window of another app does not count");
        check(!Spot.noSecureWindow(WINDOWS.replace("fl=KEEP", "fl=SECURE KEEP"), "a.game"), "secure");
        final String head = "WINDOW MANAGER WINDOWS (dumpsys window windows)\n";
        final String tail = " mTopFocusedDisplayId=0\n";
        final String other = "  Window #2 Window{3 u0 Launcher}:\n      fl=KEEP_SCREEN_ON\n";
        final String partial = "  Window #3 Window{4 u0 a.game/a.game.Dialog}:\n      attrs not available\n";
        check(Spot.noSecureWindow(WINDOWS + other, "a.game"), "another window after the game");
        unknown("", "a.game");
        unknown("Permission Denial: cannot dump WindowManager", "a.game");
        unknown(partial, "a.game");
        unknown(partial + other, "a.game");
        unknown(WINDOWS + partial, "a.game");  // every matching window needs its flags
        unknown(WINDOWS.replace("fl=KEEP_SCREEN_ON FULLSCREEN", "fl="), "a.game");
        check(!Spot.noSecureWindow(partial + WINDOWS.replace("fl=KEEP", "fl=SECURE KEEP"), "a.game"), "known secure beats unknown");
        final String noMatch = "Bad window command, or no windows match: a.game\nUse -h for help.\n";
        for (String missing : new String[]{head + other, noMatch}) {
            try {
                Spot.noSecureWindow(missing, "a.game");
                check(false, "gone");
            } catch (Spot.Gone e) {  // possible departure: confirm with the full list
            }
        }
        check(Spot.confirmedGone(head + other + tail, "a.game"), "unfiltered list confirms departure");
        check(!Spot.confirmedGone(head + other, "a.game"), "window list ended before the completion marker");
        check(!Spot.confirmedGone("", "a.game"), "missing confirmation");
        check(!Spot.confirmedGone(noMatch, "a.game"), "unsupported named query is not confirmation");
        check(!Spot.confirmedGone(head + WINDOWS + tail, "a.game"), "game still present in the full list");
        check(!Spot.confirmedGone(head + partial + other + tail, "a.game"), "game has a window without readable flags");
        check(!Spot.confirmedGone(head + WINDOWS.replace("fl=KEEP", "fl=SECURE KEEP") + tail, "a.game"), "secure is not departure");
        check(!Spot.confirmedGone(other, "a.game"), "no unfiltered header");
        check(!Spot.confirmedGone(head, "a.game"), "header without readable windows");
        check(!Spot.confirmedGone(head + other + tail + "*** SERVICE 'window' DUMP TIMEOUT (1000ms) EXPIRED ***", "a.game"), "timed out full dump");
        // This is the confirmation path Live uses after the watcher's fourth failure.
        try {
            Spot.noSecureWindow(noMatch, "a.game");
            check(false, "no match is only a possible departure");
        } catch (Spot.Gone e) {
            check(Spot.confirmedGone(e, "a.game", () -> head + other + tail), "confirmed close");
            check(!Spot.confirmedGone(e, "a.game", () -> head + WINDOWS + tail), "named dump missed a still-present window");
            check(!Spot.confirmedGone(e, "a.game", () -> { throw new java.io.IOException("window service failed"); }), "confirmation read error");
        }
        try {
            Spot.noSecureWindow(partial, "a.game");
            check(false, "partial dump is not safe");
        } catch (IllegalStateException e) {
            check(!Spot.confirmedGone(e, "a.game", () -> { throw new AssertionError("unexpected full dump"); }), "unknown does not get a free retry");
        }
        check(s.samePlace(Spot.find(NEW, "a.game")) && !s.samePlace(Spot.find(OLD, "a.game")), "place");
        System.out.println("spot ok");
    }
}
