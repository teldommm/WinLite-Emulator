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
    private long session;

    public static DirectXInputSlots open(File tmpDir) throws IOException {
        System.loadLibrary("winlator");
        Files.createDirectories(tmpDir.toPath());
        File directory = Files.createTempDirectory(tmpDir.toPath(), "winlite-xinput-").toFile();
        DirectXInputSlots slots = new DirectXInputSlots(directory);
        try {
            slots.session = nativeOpen(directory.getAbsolutePath().getBytes(java.nio.charset.StandardCharsets.UTF_8));
            return slots;
        } finally {
            if (slots.session == 0) directory.delete();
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

    // The writer holds this monitor across JNI, excluding close/munmap.
    long handleLocked() {
        assert Thread.holdsLock(this);
        return session;
    }

    @Override
    public synchronized void close() {
        if (session == 0) return;
        nativeClose(session);
        session = 0;
        if (!directory.delete() && directory.exists()) Log.w(TAG, "Cannot remove " + directory);
    }

    private File path(int slot) {
        return new File(directory, "pad" + slot);
    }

    private static native long nativeOpen(byte[] directory) throws IOException;
    private static native void nativeClose(long session);
}
