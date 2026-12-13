package com.winlator.cmod.core;

import java.io.File;
import java.nio.charset.StandardCharsets;

final class NativePe {
    static { System.loadLibrary("winlite_files"); }

    interface Decoder<T> {
        T png(byte[] data);
        T argb(int[] pixels, int width, int height);
    }

    static <T> T icon(File file, Decoder<T> decoder) {
        return read(file.getAbsolutePath().getBytes(StandardCharsets.UTF_8), decoder);
    }

    private static native <T> T read(byte[] path, Decoder<T> decoder);
}
