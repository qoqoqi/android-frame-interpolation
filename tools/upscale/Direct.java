import android.graphics.PixelFormat;
import android.hardware.HardwareBuffer;
import android.hardware.SyncFence;
import android.media.Image;
import android.media.ImageReader;
import android.media.ImageWriter;
import android.os.Looper;
import android.view.Surface;
import android.view.SurfaceControl;
import java.io.File;
import java.time.Duration;
import java.util.concurrent.locks.LockSupport;

public final class Direct {
    static native int run();
    static ImageReader reader;
    static ImageWriter writer;
    static Image input, output;
    static HardwareBuffer src, dst;
    static long start, end, last=-1, due, period;
    static int count;

    static void waitReady(Image image) throws Exception {
        try (SyncFence fence=image.getFence()) {
            if (fence.isValid() && !fence.await(Duration.ofSeconds(2)))
                throw new IllegalStateException("buffer fence timeout");
        }
    }

    static boolean next() throws Exception {
        if (start==0) {
            start=due=System.nanoTime();
            end=start+21000000000L;
        }
        while (System.nanoTime()<end) {
            LockSupport.parkNanos(due-System.nanoTime());
            input=reader.acquireLatestImage();
            if (input==null || input.getTimestamp()==last) {
                if (input!=null) input.close();
                LockSupport.parkNanos(300000);
                continue;
            }
            last=input.getTimestamp();
            output=writer.dequeueInputImage();
            waitReady(input);
            waitReady(output);
            src=input.getHardwareBuffer();
            dst=output.getHardwareBuffer();
            return true;
        }
        return false;
    }

    static HardwareBuffer buffer(int index) { return index==0 ? src : dst; }

    static void post() {
        src.close();
        dst.close();
        input.close();
        input=null;
        writer.queueInputImage(output);
        output=null;
        count++;
        due+=period;
        if (System.nanoTime()>due+period) due=System.nanoTime();
    }

    public static void main(String[] args) throws Throwable {
        Looper.prepareMainLooper();
        period=1000000000L/Integer.parseInt(args[0]);
        Live.W=852;
        Live.H=480;
        Live.screenW=1920;
        Live.screenH=1080;
        Live.findApps();
        if (Live.apps==null) throw new IllegalStateException();
        System.load(new File("direct.so").getAbsolutePath());
        Surface surface=Scene.show(Live.W, Live.H);
        try {
            reader=ImageReader.newInstance(Live.W,Live.H,PixelFormat.RGBA_8888,4,
                HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE);
            writer=new ImageWriter.Builder(surface).setMaxImages(3).setWidthAndHeight(Live.W,Live.H)
                .setHardwareBufferFormat(HardwareBuffer.RGBA_8888)
                .setUsage(HardwareBuffer.USAGE_GPU_COLOR_OUTPUT | HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE).build();
            Live.mirror(reader.getSurface());
            if (run()!=0 || count==0) throw new IllegalStateException("direct AA failed");
            System.out.println("SCENE "+start+" "+System.nanoTime()+" "+count);
        } finally {
            if (input!=null) input.close();
            if (output!=null) output.close();
            if (Live.token!=null) Live.control.getMethod(Live.control==SurfaceControl.class ?
                "destroyDisplay":"destroyVirtualDisplay",android.os.IBinder.class).invoke(null,Live.token);
            if (Live.vd!=null) Live.vd.release();
            if (writer!=null) writer.close();
            if (reader!=null) reader.close();
            surface.release();
            Live.sc.release();
            Live.apps.release();
        }
        System.exit(0);
    }
}
