package com.winlator.cmod.winhandler;

import android.app.ActivityManager;
import android.content.Context;
import android.graphics.Bitmap;
import com.winlator.cmod.XServerDisplayActivity;
import com.winlator.cmod.core.CPUStatus;
import com.winlator.cmod.core.NativeMetrics;
import com.winlator.cmod.ui.ProcessRowData;
import com.winlator.cmod.ui.TaskManagerPanelState;
import com.winlator.cmod.widget.NativeX11View;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.LongBuffer;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ScheduledFuture;

public final class TaskManagerSidebar {
    static { System.loadLibrary("ludashix11"); }
    private static native void nativeIcons(long display, byte[] records, long[] previousKeys,
                                           long[] keys, byte[][] images);

    private final XServerDisplayActivity activity;
    private final TaskManagerPanelState state;
    private volatile Run active;
    private ScheduledFuture<?> timer;

    public TaskManagerSidebar(XServerDisplayActivity activity, TaskManagerPanelState state) {
        this.activity = activity;
        this.state = state;
    }

    public void start() {
        if (active != null) return;
        Run run = new Run();
        active = run;
        activity.getWinHandler().setOnGetProcessInfoListener(run);
        timer = NativeMetrics.every(1000, run::tick);
    }

    public void stop() {
        if (active == null) return;
        active = null;
        timer.cancel(false);
        timer = null;
        activity.getWinHandler().setOnGetProcessInfoListener(null);
    }

    public void updateNow() {
        Run run = active;
        if (run != null) activity.getWinHandler().listProcesses(run);
    }

    // Only the serial metrics worker touches these caches. Each opening owns a
    // separate listener so in-flight work cannot publish into another session.
    private final class Run implements OnGetProcessInfoListener {
        private final long[] metrics = new long[NativeMetrics.COUNT];
        private long[] previousKeys = new long[0];
        private Map<LongBuffer, Bitmap> icons = new HashMap<>();
        private Map<Integer, ProcessInfo> rows = new HashMap<>();
        private List<ProcessRowData> previous;
        private String lastCpu, lastMemory;

        void tick() {
            if (active != this) return;
            activity.getWinHandler().listProcesses(this);
            NativeMetrics.read(NativeMetrics.CPU | NativeMetrics.MEMORY | NativeMetrics.FREQUENCY, metrics);
            String cpu = CPUStatus.panelLabel(metrics);
            long total = metrics[NativeMetrics.TOTAL_KIB], avail = metrics[NativeMetrics.AVAILABLE_KIB];
            String memory = total > 0 && avail >= 0
                    ? formatMemoryPair((total - avail) * 1024L, total * 1024L) : androidMemory();
            if (cpu.equals(lastCpu) && memory.equals(lastMemory)) return;
            lastCpu = cpu;
            lastMemory = memory;
            activity.runOnUiThread(() -> {
                if (active != this) return;
                state.setCpuLabel(cpu);
                state.setMemoryLabel(memory);
            });
        }

        @Override public void onProcesses(byte[] records) {
            if (active == this) NativeMetrics.afterSamples(() -> publish(records));
        }

        private void publish(byte[] records) {
            if (active != this) return;
            int count = records.length / ProcessInfo.SIZE;
            ByteBuffer data = ByteBuffer.wrap(records).order(ByteOrder.LITTLE_ENDIAN);
            long[] keys = new long[4 * count];
            byte[][] images = new byte[count][];
            if (count > 0 && activity.getXServerView() instanceof NativeX11View view)
                nativeIcons(view.nativeDisplayHandle(), records, previousKeys, keys, images);

            Map<LongBuffer, Bitmap> nextIcons = new HashMap<>();
            Map<Integer, ProcessInfo> nextRows = new HashMap<>();
            List<ProcessRowData> next = new ArrayList<>(count);
            for (int i = 0; i < count; ++i) {
                Bitmap icon = null;
                if (keys[i * 4] != 0) {
                    LongBuffer key = LongBuffer.wrap(keys, i * 4, 4).slice();
                    icon = icons.get(key);
                    if (icon == null) icon = nextIcons.get(key);
                    if (icon == null && images[i] != null) {
                        ByteBuffer pixels = ByteBuffer.wrap(images[i]).order(ByteOrder.LITTLE_ENDIAN);
                        icon = Bitmap.createBitmap(pixels.getInt(), pixels.getInt(), Bitmap.Config.ARGB_8888);
                        icon.copyPixelsFromBuffer(pixels.slice());
                    }
                    if (icon != null) nextIcons.put(key, icon);
                }
                int offset = i * ProcessInfo.SIZE;
                int pid = data.getInt(offset + 9);
                ProcessInfo item = ProcessInfo.read(data, offset, pid, icon, rows.get(pid));
                if (nextRows.put(pid, item) != null) return;
                next.add(item.row);
            }
            previousKeys = keys;
            icons = nextIcons;
            rows = nextRows;
            if (next.equals(previous)) return;
            previous = next;
            activity.runOnUiThread(() -> {
                if (active == this) state.setProcesses(next);
            });
        }
    }

    private String formatMemoryPair(long usedBytes, long totalBytes) {
        final double gib = 1024.0 * 1024.0 * 1024.0;
        if (totalBytes >= gib) {
            return String.format(Locale.US, "%.1f / %.1f GB", usedBytes / gib, totalBytes / gib);
        }

        final double mib = 1024.0 * 1024.0;
        return String.format(Locale.US, "%.0f / %.0f MB", usedBytes / mib, totalBytes / mib);
    }

    private String androidMemory() {
        ActivityManager activityManager =
                (ActivityManager) activity.getSystemService(Context.ACTIVITY_SERVICE);
        ActivityManager.MemoryInfo memoryInfo = new ActivityManager.MemoryInfo();
        activityManager.getMemoryInfo(memoryInfo);
        long usedMem = memoryInfo.totalMem - memoryInfo.availMem;

        return formatMemoryPair(usedMem, memoryInfo.totalMem);
    }
}
