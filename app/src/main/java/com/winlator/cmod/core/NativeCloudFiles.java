package com.winlator.cmod.core;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

public final class NativeCloudFiles {
    static { System.loadLibrary("winlite_files"); }
    private NativeCloudFiles() {}

    public static List<String> saves(File folder, boolean recursive) throws IOException {
        byte[] data = listFiles(NativeFiles.path(folder), recursive);
        List<String> result = new ArrayList<>();
        // Refuse undecodable paths instead of addressing a different file via U+FFFD.
        var decoder = StandardCharsets.UTF_8.newDecoder();
        for (int i = 0, start = 0; i < data.length; i++) {
            if (data[i] != 0) continue;
            result.add(decoder.decode(ByteBuffer.wrap(data, start, i - start)).toString());
            start = i + 1;
        }
        return result;
    }

    /** Null denotes a missing file. Incomplete reads throw. */
    public static String sha(File file) throws IOException {
        return checksum(NativeFiles.path(file));
    }

    public static byte[] readUpload(File file, String hash) throws IOException {
        return upload(NativeFiles.path(file), hash.getBytes(StandardCharsets.US_ASCII));
    }

    public static void stageDownload(File file, byte[] data, String hash) throws IOException {
        stage(NativeFiles.path(file), data, hash.getBytes(StandardCharsets.US_ASCII));
    }

    public static void copyVerified(File from, File to, String hash, String previous) throws IOException {
        copyChecked(NativeFiles.path(from), NativeFiles.path(to), hash.getBytes(StandardCharsets.US_ASCII),
                previous == null ? null : previous.getBytes(StandardCharsets.US_ASCII));
    }

    private static native byte[] listFiles(byte[] folder, boolean recursive) throws IOException;
    private static native String checksum(byte[] file) throws IOException;
    private static native byte[] upload(byte[] file, byte[] expected) throws IOException;
    private static native void stage(byte[] file, byte[] data, byte[] expected) throws IOException;
    private static native void copyChecked(byte[] from, byte[] to, byte[] expected, byte[] previous)
            throws IOException;
}
