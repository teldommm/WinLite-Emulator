package com.winlator.cmod.midi;

import android.content.Context;
import android.content.res.AssetManager;
import android.os.Process;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

public final class MidiHandler {
    static { System.loadLibrary("winlite_midi"); }
    private long handle;

    public synchronized void start(Context context, String name) throws IOException {
        if (handle != 0) return;
        if (!MidiManager.validName(name)) throw new IOException("Invalid SoundFont filename");
        boolean bundled = MidiManager.DEFAULT_SF2_FILE.equals(name);
        AssetManager assets = bundled ? context.getAssets() : null;
        String path = bundled ? MidiManager.SF2_ASSETS_DIR + "/" + name
                : new File(MidiManager.getSoundFontDir(context), name).getAbsolutePath();
        byte[] source = path.getBytes(StandardCharsets.UTF_8);
        Thread thread = new Thread(() -> {
            try {
                Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO);
                run(handle, assets, source);
            } catch (IOException | RuntimeException e) {
                Log.e("MidiHandler", "MIDI output failed", e);
            } finally {
                synchronized (MidiHandler.this) {
                    destroy(handle);
                    handle = 0;
                }
            }
        }, "WinLite-MIDI");
        handle = create();
        try {
            thread.start();
        } catch (RuntimeException | Error failure) {
            destroy(handle);
            handle = 0;
            throw failure;
        }
    }

    public synchronized void stop() {
        if (handle != 0) signal(handle);
    }

    static boolean accepts(File file) {
        return valid(file.getAbsolutePath().getBytes(StandardCharsets.UTF_8));
    }

    private static native long create() throws IOException;
    private static native void run(long handle, AssetManager assets, byte[] source) throws IOException;
    private static native void signal(long handle);
    private static native void destroy(long handle);
    private static native boolean valid(byte[] path);
}
