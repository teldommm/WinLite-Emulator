package com.winlator.cmod.core;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;

final class NativeFiles {
    static { System.loadLibrary("winlite_files"); }
    private final Callback<File> callback;

    private NativeFiles(Callback<File> callback) { this.callback = callback; }
    private void copied(byte[] path) {
        callback.call(new File(new String(path, StandardCharsets.UTF_8)));
    }
    static byte[] path(File file) {
        return file.getAbsolutePath().getBytes(StandardCharsets.UTF_8);
    }
    static boolean copy(File from, File to, Callback<File> listener, int mode) {
        try {
            copyTree(path(from), path(to), listener == null ? null : new NativeFiles(listener), mode, null);
            return true;
        } catch (IOException failed) {
            return false;
        }
    }

    static native void copyTree(byte[] from, byte[] to, NativeFiles listener, int mode,
                                java.util.function.LongPredicate progress) throws IOException;
    static native void linkTo(byte[] target, byte[] file) throws IOException;
    static native void remove(byte[] file, boolean clear) throws IOException;
    static native boolean empty(byte[] file) throws IOException;
    static native boolean equal(byte[] a, byte[] b) throws IOException;
    static native byte[] load(byte[] file) throws IOException;
    static native void store(byte[] file, byte[] data, InputStream input) throws IOException;
    static native boolean contains(byte[] file, byte[][] markers) throws IOException;
}
