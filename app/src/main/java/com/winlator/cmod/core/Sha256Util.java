package com.winlator.cmod.core;

import android.content.Context;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;

/** Streaming SHA-256 for versioning packaged components. */
public final class Sha256Util {
    private Sha256Util() {}

    public static byte[] calculate(Context context, String asset) throws IOException {
        try (InputStream input = context.getAssets().open(asset)) {
            return calculate(input);
        }
    }

    public static byte[] calculate(InputStream input) throws IOException {
        return stream(input);
    }

    static { System.loadLibrary("winlite_files"); }
    private static native byte[] stream(InputStream input) throws IOException;
    public static native String hex(byte[] data);
    static native boolean verify(byte[] data, byte[] hex) throws IOException;
    private static native String fileHex(byte[] file) throws IOException;
    private static native boolean marker(byte[] file, byte[] expected);

    public static String fileHash(File file) throws IOException {
        return fileHex(NativeFiles.path(file));
    }

    public static boolean matches(File file, byte[] expected) {
        return expected != null && marker(NativeFiles.path(file), expected);
    }

    public static void write(File marker, byte[] digest) throws IOException {
        NativeFiles.store(NativeFiles.path(marker), digest, null);
    }
}
