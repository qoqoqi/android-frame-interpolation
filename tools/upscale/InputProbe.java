import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.media.Image;
import android.media.ImageReader;
import android.os.Looper;
import android.view.Surface;
import android.view.SurfaceControl;
import java.nio.ByteBuffer;

// Synthetic full-screen producer, using Live's real display projection. No images are saved.
public class InputProbe {
    public static void main(String[] args) throws Throwable {
        Looper.prepareMainLooper();
        int h = Integer.parseInt(args[0]), w = h * 16 / 9;
        boolean enlarged = args[1].equals("enlarged");
        int capture = Integer.parseInt(args[2]);
        Live.screenW = 1920;
        Live.screenH = 1080;
        Live.W = enlarged ? 1920 : w;
        Live.H = enlarged ? 1080 : h;
        SurfaceControl.Builder builder = new SurfaceControl.Builder().setName("SRProbe")
            .setBufferSize(Live.W, Live.H).setOpaque(true);
        SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(builder, "InputProbe");
        SurfaceControl.Builder parent = new SurfaceControl.Builder().setName("SRSource");
        SurfaceControl.Builder.class.getMethod("setContainerLayer").invoke(parent);
        SurfaceControl.Builder.class.getMethod("setCallsite", String.class).invoke(parent, "InputProbe");
        Live.apps = parent.build();
        Live.sc = builder.setParent(Live.apps).build();
        Surface surface = new Surface(Live.sc);
        Bitmap pattern = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        int[] pixels = new int[w*h];
        for (int i = 0; i < pixels.length; i++) {
            int x = i % w, y = i / w;
            pixels[i] = (x < w/4 || x >= 3*w/4 || y < h/4 || y >= 3*h/4)
                ? 0xff169663 : ((x + y) % 2 == 0 ? 0xff303030 : 0xffd0d0d0);
        }
        pattern.setPixels(pixels, 0, w, 0, 0, w, h);
        Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
        String producer = Live.W + "x" + Live.H;
        Canvas c = surface.lockCanvas(null);
        if (c.getWidth() != Live.W || c.getHeight() != Live.H) throw new AssertionError();
        c.drawBitmap(pattern, null, new android.graphics.Rect(0, 0, Live.W, Live.H), paint);
        surface.unlockCanvasAndPost(c);
        try (SurfaceControl.Transaction t = new SurfaceControl.Transaction()) {
            t.getClass().getMethod("setLayerStack", SurfaceControl.class, int.class).invoke(t, Live.apps, 0);
            t.setLayer(Live.apps, 0x7ffffff0).setVisibility(Live.apps, true);
            Live.stretch(t, Live.sc);
            t.setLayer(Live.sc, 0x7ffffff0).setVisibility(Live.sc, true).apply();
        }
        Live.H = capture;
        Live.W = capture * 16 / 9;
        boolean measured = false;
        try (ImageReader reader = ImageReader.newInstance(Live.W, Live.H, PixelFormat.RGBA_8888, 3)) {
            Live.mirror(reader.getSurface());
            for (int attempt = 0; attempt < 100; attempt++) {
                Thread.sleep(20);
                try (Image im = reader.acquireLatestImage()) {
                    if (im == null) continue;
                    Image.Plane plane = im.getPlanes()[0];
                    ByteBuffer buf = plane.getBuffer();
                    int stride = plane.getRowStride(), pixel = plane.getPixelStride();
                    int cw = im.getWidth(), ch = im.getHeight();
                    int marker = stride * (ch/2) + pixel * (cw/8);
                    if (Math.abs((buf.get(marker+1)&255)-150)>5 || Math.abs((buf.get(marker)&255)-22)>5) continue;
                    long diff = 0, count = 0;
                    int min = 255, max = 0;
                    for (int y = ch/2-96; y < ch/2+96; y++)
                        for (int x = cw/2-96; x < cw/2+96; x++) {
                            int v = buf.get(stride*y + pixel*x)&255;
                            min = Math.min(v, min);
                            max = Math.max(v, max);
                            diff += Math.abs(v - ((x+y)%2 == 0 ? 48 : 208));
                            count++;
                        }
                    System.out.println("RESULT " + h + " " + producer + " " + cw + "x" + ch
                        + " " + min + " " + max + " " + (capture == h ? String.valueOf((double)diff/count) : "NA"));
                    measured = true;
                    break;
                }
            }

        } finally {
            if (Live.token != null) Live.control.getMethod(Live.control == SurfaceControl.class
                ? "destroyDisplay" : "destroyVirtualDisplay", android.os.IBinder.class).invoke(null, Live.token);
            if (Live.vd != null) Live.vd.release();
            surface.release();
            Live.sc.release();
            Live.apps.release();
        }
        System.exit(measured ? 0 : 1);
    }
}
