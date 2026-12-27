import android.graphics.PixelFormat;
import android.media.Image;
import android.media.ImageReader;
import android.os.Looper;
import android.view.SurfaceControl;
import java.nio.ByteBuffer;

// Read only summary statistics of display 0. Producer dimensions come from SurfaceFlinger separately.
public final class GameMirror {
    public static void main(String[] args) throws Throwable {
        Looper.prepareMainLooper();
        Class<?> g = Class.forName("android.hardware.display.DisplayManagerGlobal");
        Object info = g.getMethod("getDisplayInfo", int.class).invoke(g.getMethod("getInstance").invoke(null), 0);
        Live.screenW = info.getClass().getField("logicalWidth").getInt(info);
        Live.screenH = info.getClass().getField("logicalHeight").getInt(info);
        Live.H = Integer.parseInt(args[0]);
        Live.W = Live.H * 16 / 9;
        if (Live.screenW * 9 != Live.screenH * 16) throw new IllegalStateException("Expected landscape 16:9");
        Live.findApps();
        if (Live.apps == null) throw new IllegalStateException("No app container");
        int frames = 0, peak = 0;
        long previous = -1;
        try (ImageReader reader = ImageReader.newInstance(Live.W, Live.H, PixelFormat.RGBA_8888, 3)) {
            Live.mirror(reader.getSurface());
            for (int i = 0; i < 80 && frames < 5; ++i) {
                Thread.sleep(20);
                try (Image image = reader.acquireLatestImage()) {
                    if (image == null || image.getTimestamp() == previous) continue;
                    previous = image.getTimestamp();
                    if (image.getWidth() != Live.W || image.getHeight() != Live.H) throw new IllegalStateException();
                    Image.Plane plane = image.getPlanes()[0];
                    ByteBuffer b = plane.getBuffer();
                    int min = 255, max = 0;
                    for (int y = Live.H/8; y < 7*Live.H/8; y += 8)
                        for (int x = Live.W/8; x < 7*Live.W/8; x += 8) {
                            int green = b.get(y*plane.getRowStride()+x*plane.getPixelStride()+1)&255;
                            min = Math.min(green, min);
                            max = Math.max(green, max);
                        }
                    peak = Math.max(peak, max-min);
                    frames++;
                }
            }
        } finally {
            if (Live.token != null) Live.control.getMethod(Live.control == SurfaceControl.class
                ? "destroyDisplay" : "destroyVirtualDisplay", android.os.IBinder.class).invoke(null, Live.token);
            if (Live.vd != null) Live.vd.release();
            Live.apps.release();
        }
        System.out.println("MIRROR " + Live.screenW + "x" + Live.screenH + " " + Live.W + "x" + Live.H
            + " " + frames + " " + peak);
        System.exit(frames > 0 ? 0 : 1);
    }
}
