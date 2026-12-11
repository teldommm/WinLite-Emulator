package com.winlator.cmod.core;

import android.annotation.TargetApi;
import android.content.Context;
import android.os.Build;
import android.os.PerformanceHintManager;
import android.os.PowerManager;
import android.os.Process;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileReader;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.function.DoubleSupplier;

/**
 * Guest-thread ADPF policy adapted from Bannerlator's GameThreadHints (GPL-3.0),
 * originally from DroidDeck by kmnkv1 (#682), Tapuuk (#2608), and xlulx (#2914).
 * The fixed work report deliberately requests a boost while the game is below pace.
 */
@TargetApi(31)
public final class GameThreadHints implements AutoCloseable {
    public static final String EXTRA_ENABLED = "threadHints";
    private static final String TAG = "GameThreadHints";
    private static final long TARGET_NS = 10_000_000L;
    private static final long REPORTED_NS = 15_000_000L;
    private static final long REPORT_MS = 50;
    private static final long SCAN_MS = 1_000;
    private static final int MAX_PROCESSES = 3;
    private static final int MAX_THREADS = 2;
    private static final double ENTER_LOAD = 0.60;
    private static final double LEAVE_LOAD = 0.15;
    private static final int PACE_SAMPLES = 3;
    private static final int STEADY_SAMPLES = 10;

    private final Thread worker;

    public static boolean isSupported() {
        return Build.VERSION.SDK_INT >= Build.VERSION_CODES.S;
    }

    public static GameThreadHints start(Context context, DoubleSupplier sourceFps, DoubleSupplier refreshRate) {
        if (!isSupported()) return null;
        try {
            PerformanceHintManager manager = context.getSystemService(PerformanceHintManager.class);
            if (manager == null || manager.getPreferredUpdateRateNanos() < 0) return null;
            return new GameThreadHints(manager, context.getSystemService(PowerManager.class), sourceFps, refreshRate);
        } catch (RuntimeException error) {
            Log.w(TAG, "ADPF unavailable", error);
            return null;
        }
    }

    private GameThreadHints(PerformanceHintManager manager, PowerManager power,
                            DoubleSupplier sourceFps, DoubleSupplier refreshRate) {
        worker = new Thread(() -> run(manager, power, sourceFps, refreshRate), "WinLiteGameThreadHints");
        worker.setDaemon(true);
        worker.start();
    }

    @Override
    public void close() {
        worker.interrupt();
    }

    private void run(PerformanceHintManager manager, PowerManager power,
                     DoubleSupplier sourceFps, DoubleSupplier refreshRate) {
        PerformanceHintManager.Session session = null;
        Set<Integer> boosted = Collections.emptySet();
        ArrayDeque<Double> rates = new ArrayDeque<>();
        int steadySamples = 0;
        long nextScan = System.nanoTime();
        try {
            Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND);
            Scanner scanner = new Scanner();
            while (!Thread.currentThread().isInterrupted()) {
                long now = System.nanoTime();
                if (now - nextScan >= 0) {
                    nextScan = now + SCAN_MS * 1_000_000;
                    Map<Integer, Double> busy = scanner.sample();
                    rates.addLast(sourceFps.getAsDouble());
                    if (rates.size() > PACE_SAMPLES) rates.removeFirst();
                    double fps = rates.stream().mapToDouble(Double::doubleValue).average().orElse(0);
                    boolean paced = rates.size() == PACE_SAMPLES && holdsPace(fps, refreshRate.getAsDouble());
                    steadySamples = paced ? steadySamples + 1 : 0;
                    boolean limitPower = power != null && (power.isPowerSaveMode()
                            || power.getCurrentThermalStatus() >= PowerManager.THERMAL_STATUS_CRITICAL);
                    Set<Integer> next = limitPower || steadySamples >= STEADY_SAMPLES
                            ? Collections.emptySet() : selectThreads(boosted, busy, paced);
                    if (Thread.currentThread().isInterrupted()) break;
                    if (!next.equals(boosted)) {
                        if (session != null) session.close();
                        session = null;
                        boosted = Collections.emptySet();
                        if (!next.isEmpty()) {
                            try {
                                session = manager.createHintSession(
                                        next.stream().mapToInt(Integer::intValue).toArray(), TARGET_NS);
                            } catch (IllegalArgumentException | SecurityException error) {
                                // A sampled thread can exit before Android validates the TID.
                                Log.d(TAG, "ADPF rejected sampled threads " + next, error);
                            }
                            if (session != null) boosted = next;
                        }
                        Log.d(TAG, "Active guest thread hints: " + boosted);
                    }
                }
                if (session != null && !Thread.currentThread().isInterrupted()) {
                    session.reportActualWorkDuration(REPORTED_NS);
                }
                Thread.sleep(session != null ? REPORT_MS : SCAN_MS);
            }
        } catch (InterruptedException ignored) {
            // Game paused or ended.
        } catch (RuntimeException error) {
            Log.w(TAG, "Guest thread hints stopped", error);
        } finally {
            if (session != null) session.close();
        }
    }

    static boolean holdsPace(double fps, double refreshRate) {
        if (fps < 10 || refreshRate <= 0) return false;
        for (int divisor = 1; divisor <= 4; divisor++) {
            double target = refreshRate / divisor;
            if (Math.abs(fps - target) < target * 0.08) return true;
        }
        return false;
    }

    static Set<Integer> selectThreads(Set<Integer> boosted, Map<Integer, Double> busy, boolean paced) {
        List<Integer> candidates = new ArrayList<>();
        for (Map.Entry<Integer, Double> thread : busy.entrySet()) {
            boolean alreadyBoosted = boosted.contains(thread.getKey());
            if ((!paced || alreadyBoosted) && thread.getValue() >= (alreadyBoosted ? LEAVE_LOAD : ENTER_LOAD)) {
                candidates.add(thread.getKey());
            }
        }
        candidates.sort((a, b) -> {
            int currentFirst = Boolean.compare(boosted.contains(b), boosted.contains(a));
            return currentFirst != 0 ? currentFirst : Double.compare(busy.get(b), busy.get(a));
        });
        return new LinkedHashSet<>(candidates.subList(0, Math.min(MAX_THREADS, candidates.size())));
    }

    private static final class Scanner {
        private final long ticksPerSecond = Math.max(1, Os.sysconf(OsConstants._SC_CLK_TCK));
        private final int uid = Process.myUid();
        private final int self = Process.myPid();
        private final byte[] statBuffer = new byte[2048];
        private final ThreadPlacementController.StatSample stat = new ThreadPlacementController.StatSample();
        private Map<Integer, Long> lastProcesses = Collections.emptyMap();
        private Map<Integer, Long> lastThreads = Collections.emptyMap();
        private Map<Integer, Double> lastBusy = Collections.emptyMap();
        private long lastTime;

        Map<Integer, Double> sample() {
            long now = System.nanoTime();
            double seconds = (now - lastTime) / 1e9;
            lastTime = now;
            Map<Integer, Long> processes = new HashMap<>();
            Map<Integer, Long> processLoad = new HashMap<>();
            for (String pidName : ProcessHelper.listRunningWineProcesses()) {
                int pid = Integer.parseInt(pidName);
                File dir = new File("/proc", pidName);
                if (pid == self || !isOwned(dir) || !readStat(new File(dir, "stat"))
                        || isBackgroundProcess(stat.name)) continue;
                long ticks = stat.utime + stat.stime;
                processes.put(pid, ticks);
                long delta = ticks - lastProcesses.getOrDefault(pid, ticks);
                if (delta > 0) processLoad.put(pid, delta);
            }
            lastProcesses = processes;

            List<Integer> top = new ArrayList<>(processLoad.keySet());
            top.sort((a, b) -> Long.compare(processLoad.get(b), processLoad.get(a)));
            Map<Integer, Long> threads = new HashMap<>();
            Map<Integer, Double> busy = new HashMap<>();
            for (int pid : top.subList(0, Math.min(MAX_PROCESSES, top.size()))) {
                File[] taskDirs = new File("/proc/" + pid + "/task").listFiles();
                if (taskDirs == null) continue;
                for (File task : taskDirs) {
                    if (!readStat(new File(task, "stat"))) continue;
                    int tid = Integer.parseInt(task.getName());
                    long ticks = stat.utime + stat.stime;
                    threads.put(tid, ticks);
                    Long previous = lastThreads.get(tid);
                    if (previous != null && seconds > 0 && ticks >= previous) {
                        double share = (ticks - previous) / (ticksPerSecond * seconds);
                        busy.put(tid, (share + lastBusy.getOrDefault(tid, 0.0)) / 2);
                    }
                }
            }
            lastThreads = threads;
            lastBusy = busy;
            return busy;
        }

        private boolean isOwned(File dir) {
            try {
                if (Os.stat(dir.getPath()).st_uid == uid) return true;
            } catch (ErrnoException error) {
                return false;
            }
            // Linux can expose a non-dumpable process's proc directory as root-owned.
            try (BufferedReader status = new BufferedReader(new FileReader(new File(dir, "status")))) {
                for (String line; (line = status.readLine()) != null;) {
                    if (line.startsWith("Uid:")) {
                        return Integer.parseInt(line.substring(4).trim().split("\\s+", 2)[0]) == uid;
                    }
                }
            } catch (IOException | NumberFormatException ignored) {
            }
            return false;
        }

        private boolean readStat(File file) {
            try (FileInputStream in = new FileInputStream(file)) {
                int count = in.read(statBuffer);
                return count > 0 && ThreadPlacementController.parseStat(
                        new String(statBuffer, 0, count, StandardCharsets.ISO_8859_1), stat);
            } catch (IOException error) {
                return false;
            }
        }

        private boolean isBackgroundProcess(String name) {
            switch (name.toLowerCase(Locale.ROOT)) {
                case "steam":
                case "steam.exe":
                case "steamwebhelper":
                case "steamwebhelper.":
                case "steamservice.ex":
                case "wineserver":
                case "wineserver64":
                case "services.exe":
                case "explorer.exe":
                    return true;
                default:
                    return false;
            }
        }
    }
}
