package com.winlator.cmod.core;

import android.os.Process;
import android.util.Log;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/** One serial worker for all visible metrics consumers. Idle threads expire. */
public final class NativeMetrics {
    public static final int CPU = 1, MEMORY = 2, TEMPERATURE = 4, GPU = 8, POWER = 16, FREQUENCY = 32;
    public static final int USAGE = 0, TOTAL_KIB = 1, AVAILABLE_KIB = 2, CELSIUS = 3,
            BUSY = 4, CURRENT = 5, VOLTAGE = 6, WATTS = 7, MHZ = 8, COUNT = 9;

    private static final ScheduledThreadPoolExecutor worker = new ScheduledThreadPoolExecutor(1,
            job -> new Thread(() -> {
                Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND);
                job.run();
            }, "WinLite-metrics"));
    static {
        System.loadLibrary("ludashix11");
        worker.setRemoveOnCancelPolicy(true);
        worker.setKeepAliveTime(5, TimeUnit.SECONDS);
        worker.allowCoreThreadTimeOut(true);
    }

    private NativeMetrics() {}
    public static ScheduledFuture<?> every(long intervalMs, Runnable sample) {
        return worker.scheduleWithFixedDelay(() -> {
            try { sample.run(); }
            catch (RuntimeException e) { Log.w("WinLite-metrics", "Sample failed", e); }
        }, 0, intervalMs, TimeUnit.MILLISECONDS);
    }
    public static void afterSamples(Runnable cleanup) { worker.execute(cleanup); }
    public static synchronized native void stopGpu();
    public static synchronized native void read(int mask, long[] values);
}
