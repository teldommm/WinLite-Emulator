package com.winlator.cmod.inputcontrols;

import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;

/** Per-session shared state for the WinLite Direct XInput DLLs. */
public final class DirectXInputSlots implements AutoCloseable {
    public static final String ENV_SLOTS = "WINLITE_XINPUT_SLOTS";
    private static final String TAG = "DirectXInput";
    private static final int SLOT_COUNT = 4;

    private final File directory;
    private final long[] handles = new long[SLOT_COUNT];

    public static DirectXInputSlots open(File tmpDir) throws IOException {
        System.loadLibrary("winlator");
        Files.createDirectories(tmpDir.toPath());
        File directory = Files.createTempDirectory(tmpDir.toPath(), "winlite-xinput-").toFile();
        DirectXInputSlots slots = new DirectXInputSlots(directory);
        boolean ready = false;
        try {
            for (int i = 0; i < SLOT_COUNT; i++) {
                slots.handles[i] = nativeOpen(slots.path(i).getAbsolutePath(), i);
                if (slots.handles[i] == 0) throw new IOException("Cannot open XInput slot " + i);
            }
            ready = true;
            return slots;
        } finally {
            if (!ready) slots.close();
        }
    }

    private DirectXInputSlots(File directory) {
        this.directory = directory;
    }

    public String environmentValue() {
        StringBuilder paths = new StringBuilder();
        for (int i = 0; i < SLOT_COUNT; i++) {
            if (i != 0) paths.append(';');
            paths.append(i).append('=').append(path(i).getAbsolutePath());
        }
        return paths.toString();
    }

    public synchronized void publish(int slot, int buttons, int lx, int ly, int rx, int ry,
                                     int lt, int rt, int hatX, int hatY) {
        long handle = handles[slot];
        if (handle != 0) nativePublish(handle, true, buttons, lx, ly, rx, ry, lt, rt, hatX, hatY);
    }

    public synchronized void setConnected(int slot, boolean connected) {
        long handle = handles[slot];
        if (handle != 0) nativePublish(handle, connected, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    }

    @Override
    public synchronized void close() {
        for (int i = 0; i < SLOT_COUNT; i++) {
            if (handles[i] != 0) {
                nativeClose(handles[i]);
                handles[i] = 0;
            }
            File path = path(i);
            if (!path.delete() && path.exists()) Log.w(TAG, "Cannot remove " + path);
        }
        if (!directory.delete() && directory.exists()) Log.w(TAG, "Cannot remove " + directory);
    }

    private File path(int slot) {
        return new File(directory, "pad" + slot);
    }

    private static native long nativeOpen(String path, int slot);
    private static native void nativePublish(long handle, boolean connected, int buttons,
                                             int lx, int ly, int rx, int ry, int lt, int rt, int hatX, int hatY);
    private static native void nativeClose(long handle);
}
