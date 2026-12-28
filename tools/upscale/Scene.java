import android.graphics.PixelFormat;
import android.media.Image;
import android.media.ImageReader;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.view.Surface;
import android.view.SurfaceControl;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.util.concurrent.locks.LockSupport;

// Run under app_process with a game in the foreground. "save" writes raw
// RGB frames in the shell working directory for offline pose matching.
public final class Scene {
    static native int display(Surface s, int fd);

    static Surface show(int width, int height) throws Throwable {
        SurfaceControl.Builder b = new SurfaceControl.Builder().setName("SR4Demo")
            .setBufferSize(width,height).setFormat(PixelFormat.RGBA_8888).setOpaque(false);
        SurfaceControl.Builder.class.getMethod("setCallsite",String.class).invoke(b,"Scene");
        Live.sc=b.build();
        try (SurfaceControl.Transaction t=new SurfaceControl.Transaction()) {
            Class<?> tc=SurfaceControl.Transaction.class;
            tc.getMethod("setLayerStack",SurfaceControl.class,int.class).invoke(t,Live.sc,0);
            tc.getMethod("setMatrix",SurfaceControl.class,float.class,float.class,float.class,float.class)
                .invoke(t,Live.sc,1920f/width,0f,0f,1080f/height);
            tc.getMethod("setRelativeLayer",SurfaceControl.class,SurfaceControl.class,int.class)
                .invoke(t,Live.sc,Live.apps,1);
            t.setAlpha(Live.sc,0.999f).setVisibility(Live.sc,true).apply();
        }
        return new Surface(Live.sc);
    }

    public static void main(String[] args) throws Throwable {
        Looper.prepareMainLooper();
        boolean save = args[0].equals("save");
        boolean fast=args[0].equals("aa120");
        boolean aa=fast || args[0].equals("aa");
        boolean show=aa || args[0].equals("display");
        if (!show && !save && !args[0].equals("bench")) throw new IllegalArgumentException();
        Live.H = Integer.parseInt(args[1]);
        Live.W = Live.H == 480 ? 852 : Live.H*16/9;
        if (aa ? Live.H != 480 : Live.H != 240 && (!save || (Live.H != 480 && Live.H != 960))) throw new IllegalArgumentException();
        Live.screenW = 1920;
        Live.screenH = 1080;
        Live.findApps();
        if (Live.apps == null) throw new IllegalStateException();
        int rate = save ? (Live.H == 960 ? 4 : 25) : (fast ? 120 : 60);
        int seconds = save ? 10 : 21;
        byte[] rgb = new byte[Live.W*Live.H*3];
        byte[] row = new byte[Live.W*4];
        ParcelFileDescriptor[] pipe=show ? ParcelFileDescriptor.createPipe() : null;
        Surface output=show ? show(aa ? 852 : 1704, aa ? 480 : 960) : null;
        Thread worker=show ? new Thread(() -> {
            System.load(new java.io.File(aa ? "aa.so" : "scene.so").getAbsolutePath());
            if (display(output,pipe[0].detachFd())!=0) System.exit(3);
        }) : null;
        if (worker!=null) worker.start();
        Process child = (save || show) ? null : new ProcessBuilder("./sr4","sr4.bin","-","-")
            .redirectOutput(ProcessBuilder.Redirect.INHERIT).redirectError(ProcessBuilder.Redirect.INHERIT).start();
        int count=0;
        String stats;
        try (ImageReader reader=ImageReader.newInstance(Live.W,Live.H,PixelFormat.RGBA_8888,3);
             OutputStream sink=show ? new ParcelFileDescriptor.AutoCloseOutputStream(pipe[1]) :
                 save ? new FileOutputStream("scene"+Live.H+".rgb") : child.getOutputStream()) {
            Live.mirror(reader.getSurface());
            long last=-1, start=System.nanoTime(), end=start+seconds*1000000000L, due=start;
            while (System.nanoTime()<end) {
                LockSupport.parkNanos(due-System.nanoTime());
                try (Image im=reader.acquireLatestImage()) {
                    if (im==null || im.getTimestamp()==last) {
                        LockSupport.parkNanos(500000);
                        continue;
                    }
                    last=im.getTimestamp();
                    Image.Plane plane=im.getPlanes()[0];
                    if (plane.getPixelStride()!=4) throw new IllegalStateException();
                    ByteBuffer src=plane.getBuffer();
                    int dst=0;
                    for (int y=0;y<Live.H;y++) {
                        src.position(plane.getRowStride()*y);
                        src.get(row);
                        for (int j=0;j<row.length;j+=4) {
                            rgb[dst++]=row[j];
                            rgb[dst++]=row[j+1];
                            rgb[dst++]=row[j+2];
                        }
                    }
                }
                sink.write(rgb);
                count++;
                due+=1000000000L/rate;
                if (System.nanoTime()>due+1000000000L/rate) due=System.nanoTime();
            }
            stats="SCENE "+start+" "+System.nanoTime()+" "+count;
        } finally {
            if (Live.token!=null) Live.control.getMethod(Live.control==SurfaceControl.class ?
                "destroyDisplay":"destroyVirtualDisplay",android.os.IBinder.class).invoke(null,Live.token);
            if (Live.vd!=null) Live.vd.release();
            Live.apps.release();
        }
        if (child!=null && child.waitFor()!=0) System.exit(2);
        if (worker!=null) {
            worker.join();
            output.release();
            Live.sc.release();
        }
        System.out.println(stats);
        System.exit(count>0 ? 0 : 1);
    }
}
