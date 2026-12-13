package com.winlator.cmod.core;

import android.util.Log;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

final class ProcessSupervisor {
    static { System.loadLibrary("ludashix11"); }
    private static final String TAG = "ProcessSupervisor";
    private static final Map<Integer, ProcessSupervisor> launches = new HashMap<>();
    private static final ExecutorService callbacks = Executors.newCachedThreadPool();
    private static int sequence;
    private static boolean pumping;
    private final Callback<Integer> completion;
    private final Line[] streams;

    private ProcessSupervisor(Callback<Integer> callback, boolean debug) {
        completion = callback;
        streams = debug ? new Line[]{new Line(), new Line()} : null;
    }

    private static byte[] encode(String text) {
        if (text.indexOf(0) >= 0) throw new IllegalArgumentException("NUL in launch argument");
        return text.getBytes(StandardCharsets.UTF_8);
    }

    private static byte[] pack(String[] values) {
        StringBuilder block = new StringBuilder();
        for (String value : values) {
            if (value.indexOf(0) >= 0) throw new IllegalArgumentException("NUL in launch argument");
            block.append(value).append('\0');
        }
        return block.toString().getBytes(StandardCharsets.UTF_8);
    }

    static synchronized int launch(String[] args, String[] envp, File dir, Callback<Integer> callback,
                                   boolean guest, boolean debug) {
        try {
            EnvironmentManager.setEnvVars(envp);
            Map<String, String> env = new HashMap<>(System.getenv());
            env.putAll(EnvironmentManager.getEnvVars());
            String token = guest ? UUID.randomUUID().toString() : null;
            if (guest) env.put("WINLITE_GUEST_SESSION", token);
            else env.remove("WINLITE_GUEST_SESSION");
            String[] vars = new String[env.size()];
            int index = 0;
            for (Map.Entry<String, String> entry : env.entrySet())
                vars[index++] = entry.getKey() + "=" + entry.getValue();
            do { sequence = (sequence + 1) & Integer.MAX_VALUE; }
            while (sequence == 0 || launches.containsKey(sequence));
            int pid = start(sequence, pack(args), pack(vars), dir == null ? null : encode(dir.getAbsolutePath()),
                    guest ? encode(token) : null, debug);
            launches.put(sequence, new ProcessSupervisor(callback, debug));
            if (!pumping) {
                Thread thread = new Thread(ProcessSupervisor::pump, "WinLite-processes");
                thread.setDaemon(true);
                thread.start();
                pumping = true;
            }
            return pid;
        } catch (IOException | RuntimeException error) {
            Log.e(TAG, "Cannot start child", error);
            return -1;
        }
    }

    private static void pump() {
        byte[] buffer = new byte[16384];
        for (;;) {
            long event = nextEvent(buffer);
            int ticket = (int)(event >>> 32), value = (int)event;
            ProcessSupervisor child;
            synchronized (ProcessSupervisor.class) {
                if (ticket == 0) {
                    if (!launches.isEmpty()) continue;
                    pumping = false;
                    return;
                }
                child = value >= 65536 ? launches.remove(ticket) : launches.get(ticket);
            }
            if (value < 65536) {
                child.streams[value < 0 ? 1 : 0].append(buffer, Math.abs(value));
            } else {
                if (child.streams != null) for (Line stream : child.streams) stream.finish();
                if (child.completion != null)
                    callbacks.execute(() -> child.completion.call(value - 65536));
            }
        }
    }

    // Keep partial UTF-8 characters across reads and separate stdout from stderr.
    private static final class Line extends ByteArrayOutputStream {
        boolean cr;
        void append(byte[] bytes, int length) {
            int start = 0;
            for (int i = 0; i < length; i++) {
                byte b = bytes[i];
                if (b == '\r' || b == '\n') {
                    write(bytes, start, i - start);
                    if (b != '\n' || !cr) emit();
                    start = i + 1;
                }
                cr = b == '\r';
            }
            write(bytes, start, length - start);
        }
        void finish() { if (count != 0) emit(); }
        private void emit() {
            ProcessHelper.debugLine(new String(buf, 0, count, StandardCharsets.UTF_8));
            reset();
        }
    }

    static int run(String[] args, String[] env, File cwd, int timeout) throws IOException {
        return runTimed(pack(args), pack(env), encode(cwd.getAbsolutePath()), timeout);
    }

    private static native int runTimed(byte[] args, byte[] env, byte[] cwd, int timeout) throws IOException;
    private static native int start(int ticket, byte[] args, byte[] env, byte[] cwd,
                                    byte[] token, boolean debug) throws IOException;
    private static native long nextEvent(byte[] buffer);
}
