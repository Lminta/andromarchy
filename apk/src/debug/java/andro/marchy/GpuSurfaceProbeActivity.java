package andro.marchy;

import android.app.Activity;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowManager;
import android.widget.Toast;

import java.io.File;

/** ADB-only probe that sends an EGL-rendered hardware buffer to SurfaceFlinger. */
public final class GpuSurfaceProbeActivity extends Activity implements SurfaceHolder.Callback {
    static {
        System.loadLibrary("andromarchy_gpu_probe");
    }

    private static native int present(Surface surface, String executable);
    private static native int listenForFrame(Surface surface, String socketPath);

    private boolean submitted;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        SurfaceView view = new SurfaceView(this);
        view.getHolder().addCallback(this);
        setContentView(view);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {}

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        if (submitted || width <= 0 || height <= 0) {
            return;
        }
        submitted = true;
        Surface surface = holder.getSurface();
        boolean external = getIntent().getBooleanExtra("external_frame", false);
        String executable = new File(getFilesDir(), "gpu-buffer-probe").getPath();
        String socketPath = new File(getFilesDir(), "gpu-frame-probe.sock").getPath();
        new Thread(() -> {
            int result = external ? listenForFrame(surface, socketPath) : present(surface, executable);
            if (result != 0) {
                runOnUiThread(() -> Toast.makeText(this,
                        "GPU surface probe failed. See logcat.", Toast.LENGTH_LONG).show());
            }
        }, "gpu-surface-probe").start();
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        submitted = false;
    }
}
