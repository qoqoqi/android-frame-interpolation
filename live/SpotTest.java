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

    public static void main(String[] a) {
        Spot s = Spot.find(OLD, "a.game");
        check(s.x == 10 && s.y == 24 && s.across == 1 && s.down == 1 && s.buffer == 0 && s.layer == (1280 << 16 | 912), "Android 13");
        refused(() -> Spot.find(OLD.replace("bufferTransform=0", "bufferTransform=4"), "a.game"), "turned");
        refused(() -> Spot.find(OLD, "a.gam"), "another app");
        s = Spot.find(NEW, "a.game");
        check(s.x == 12 && s.y == 0 && s.across == 1.125f && s.down == 1.125f && s.buffer == 129832566390792L && s.layer == 0, "Android 16");
        refused(() -> Spot.find(NEW.replace("y=1.125", "y=1.125 ROT_90"), "a.game"), "turned, Android 16");
        refused(() -> Spot.find(NEW.replace("buffer=129832566390792", "nothing"), "a.game"), "only the other screen");
        check(Spot.noSecureWindow(WINDOWS, "a.game"), "the secure window of another app does not count");
        check(!Spot.noSecureWindow(WINDOWS.replace("fl=KEEP", "fl=SECURE KEEP"), "a.game"), "secure");
        refused(() -> Spot.noSecureWindow("", "a.game"), "no list");
        try {
            Spot.noSecureWindow(WINDOWS, "a.gone");
            check(false, "gone");
        } catch (Spot.Gone e) {  // told apart from a list that cannot be read
        }
        check(s.samePlace(Spot.find(NEW, "a.game")) && !s.samePlace(Spot.find(OLD, "a.game")), "place");
        System.out.println("spot ok");
    }
}
