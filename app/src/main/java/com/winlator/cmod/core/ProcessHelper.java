package com.winlator.cmod.core;

import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;

public abstract class ProcessHelper {
    public static final boolean PRINT_DEBUG = true; // FIXME change to false
    private static final CopyOnWriteArrayList<Callback<String>> debugCallbacks = new CopyOnWriteArrayList<>();
    public static void suspendProcess(int pid) {
        if (pid > 1) GuestProcesses.control(GuestProcesses.PAUSE, pid);
    }

    public static void resumeProcess(int pid) {
        if (pid > 1) GuestProcesses.control(GuestProcesses.RESUME, pid);
    }

    public static void killLauncher(int pid) {
        if (pid > 1) GuestProcesses.control(GuestProcesses.KILL, pid);
    }

    /** File the Vulkan wrapper watches (WRAPPER_PIPELINE_CACHE_REQUEST); set when Wine is launched. */
    public static volatile String pipelineCacheRequestPath;
    private static final long PIPELINE_CACHE_SAVE_TIMEOUT_MS = 30000;

    /**
     * Asks the Vulkan wrapper of every running Wine process to write its pipeline cache to disk and
     * waits for the answer. Wine is stopped with SIGTERM and killed 1.5 s later, which is far too
     * little to serialize a big cache, so without this a game that is closed from the menu never
     * keeps what it compiled. Does nothing when no wrapper is listening (cache off, stale markers).
     * Must be called with the Wine processes running (not stopped) and off the main thread.
     */
    public static void requestPipelineCacheSave() {
        final String request = pipelineCacheRequestPath;
        if (request == null) return;
        final File requestFile = new File(request);
        final File dir = requestFile.getParentFile();
        if (dir == null) return;
        try {
            if (listLiveCacheListeners(dir, requestFile.getName()).isEmpty()) return;

            final String token = Long.toString(System.nanoTime());
            final File doneFile = new File(request + ".done");
            // Written in one piece; the wrapper compares the whole content with the last token.
            java.nio.file.Files.write(requestFile.toPath(), token.getBytes(java.nio.charset.StandardCharsets.UTF_8));
            Log.i("ProcessHelper", "Asked the wrapper to save the pipeline cache");

            final long deadline = System.currentTimeMillis() + PIPELINE_CACHE_SAVE_TIMEOUT_MS;
            while (System.currentTimeMillis() < deadline) {
                if (doneFile.isFile() && token.equals(new String(
                        java.nio.file.Files.readAllBytes(doneFile.toPath()),
                        java.nio.charset.StandardCharsets.UTF_8))) {
                    Log.i("ProcessHelper", "Pipeline cache saved");
                    return;
                }
                // Every process that listened is gone: nobody is going to answer
                if (listLiveCacheListeners(dir, requestFile.getName()).isEmpty()) return;
                Thread.sleep(100);
            }
            Log.w("ProcessHelper", "Pipeline cache save timed out");
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        } catch (Exception e) {
            Log.w("ProcessHelper", "Pipeline cache save request failed: " + e);
        }
    }

    /** Processes that have a wrapper pipeline cache open: "<request>.alive.<pid>" with a live pid. */
    private static List<Integer> listLiveCacheListeners(File dir, String requestName) {
        final ArrayList<Integer> result = new ArrayList<>();
        final String prefix = requestName + ".alive.";
        final String[] names = dir.list();
        if (names == null) return result;
        for (String name : names) {
            if (!name.startsWith(prefix)) continue;
            try {
                int pid = Integer.parseInt(name.substring(prefix.length()));
                if (new File("/proc/" + pid).exists()) result.add(pid);
            } catch (NumberFormatException ignored) {
            }
        }
        return result;
    }

    /** Forgets what an earlier session left behind. */
    public static void clearPipelineCacheRequest(String request) {
        if (request == null) return;
        final File requestFile = new File(request);
        final File dir = requestFile.getParentFile();
        if (dir == null) return;
        final String[] names = dir.list();
        if (names == null) return;
        for (String name : names) {
            if (name.equals(requestFile.getName()) || name.startsWith(requestFile.getName() + ".")) {
                //noinspection ResultOfMethodCallIgnored
                new File(dir, name).delete();
            }
        }
    }

    public static void terminateAllWineProcesses() {
        requestPipelineCacheSave();
        GuestProcesses.control(GuestProcesses.TERMINATE, 0);
    }

    public static void pauseAllWineProcesses() {
        GuestProcesses.control(GuestProcesses.PAUSE, 0);
    }

    public static void resumeAllWineProcesses() {
        GuestProcesses.control(GuestProcesses.RESUME, 0);
    }

    /** Called from shutdown workers only. A stopped guest must resume before TERM. */
    public static void shutdownWine() {
        long session = GuestProcesses.session();
        resumeAllWineProcesses();
        requestPipelineCacheSave();
        GuestProcesses.shutdown(session);
    }

    public static boolean hasRunningWineProcesses() {
        return GuestProcesses.running();
    }

    public static int exec(String command) {
        return exec(command, null);
    }

    public static int exec(String command, String[] envp) {
        return exec(command, envp, null);
    }

    public static int exec(String command, String[] envp, File workingDir) {
        return exec(command, envp, workingDir, null);
    }

    public static int exec(String command, String[] envp, File workingDir, Callback<Integer> terminationCallback) {
        return launch(command, envp, workingDir, terminationCallback, false);
    }

    public static int execGuest(String command, String[] envp, File workingDir, Callback<Integer> callback) {
        return launch(command, envp, workingDir, callback, true);
    }

    private static int launch(String command, String[] envp, File workingDir,
                              Callback<Integer> terminationCallback, boolean guest) {
        return ProcessSupervisor.launch(splitCommand(command), envp, workingDir, terminationCallback,
                guest, !debugCallbacks.isEmpty());
    }

    public static boolean daemon(int pid, File executable, boolean stop) {
        return GuestProcesses.daemon(pid, NativeFiles.path(executable), stop);
    }

    public static int runTimed(String[] command, String[] envp, File dir, int timeoutMs) throws IOException {
        return ProcessSupervisor.run(command, envp, dir, timeoutMs);
    }

    static void debugLine(String line) {
        if (PRINT_DEBUG) System.out.println(line);
        for (Callback<String> callback : debugCallbacks) {
            try { callback.call(line); }
            catch (RuntimeException error) { Log.e("ProcessHelper", "Log listener failed", error); }
        }
    }

    public static void removeAllDebugCallbacks() { debugCallbacks.clear(); }
    public static void addDebugCallback(Callback<String> callback) { debugCallbacks.addIfAbsent(callback); }
    public static void removeDebugCallback(Callback<String> callback) { debugCallbacks.remove(callback); }

    public static String[] splitCommand(String command) {
        ArrayList<String> result = new ArrayList<>();
        boolean startedQuotes = false;
        StringBuilder value = new StringBuilder();
        char currChar, nextChar;
        for (int i = 0, count = command.length(); i < count; i++) {
            currChar = command.charAt(i);

            if (startedQuotes) {
                if (currChar == '"') {
                    startedQuotes = false;
                    if (value.length() != 0) {
                        value.append('"');
                        result.add(value.toString());
                        value.setLength(0);
                    }
                }
                else value.append(currChar);
            }
            else if (currChar == '"') {
                startedQuotes = true;
                value.append('"');
            }
            else {
                nextChar = i < count-1 ? command.charAt(i+1) : '\0';
                if (currChar == ' ' || (currChar == '\\' && nextChar == ' ')) {
                    if (currChar == '\\') {
                        value.append(' ');
                        i++;
                    }
                    else if (value.length() != 0) {
                        result.add(value.toString());
                        value.setLength(0);
                    }
                }
                else {
                    value.append(currChar);
                    if (i == count-1) {
                        result.add(value.toString());
                        value.setLength(0);
                    }
                }
            }
        }

        return result.toArray(new String[0]);
    }

    public static int getAffinityMask(String cpuList) {
        if (cpuList == null || cpuList.isEmpty()) return 0;
        String[] values = cpuList.split(",");
        int affinityMask = 0;
        for (String value : values) {
            byte index = Byte.parseByte(value);
            affinityMask |= (int)Math.pow(2, index);
        }
        return affinityMask;
    }

    public static int getAffinityMask(boolean[] cpuList) {
        int affinityMask = 0;
        for (int i = 0; i < cpuList.length; i++) {
            if (cpuList[i]) affinityMask |= (int)Math.pow(2, i);
        }
        return affinityMask;
    }

    public static int getAffinityMask(int from, int to) {
        int affinityMask = 0;
        for (int i = from; i < to; i++) affinityMask |= (int)Math.pow(2, i);
        return affinityMask;
    }

    public static ArrayList<String> listRunningWineProcesses() {
        ArrayList<String> result = new ArrayList<>();
        for (int id : GuestProcesses.pids()) result.add(Integer.toString(id));
        return result;
    }
}
