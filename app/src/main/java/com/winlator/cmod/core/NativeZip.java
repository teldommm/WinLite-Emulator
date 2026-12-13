package com.winlator.cmod.core;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.List;

/** ZIP operations cross JNI once per archive. The caller owns the input stream. */
public final class NativeZip {
    static { System.loadLibrary("winlite_files"); }
    private NativeZip() {}

    private static byte[][] encode(List<String> names) {
        if (names == null) return null;
        byte[][] result = new byte[names.size()][];
        for (int i = 0; i < result.length; ++i)
            result[i] = names.get(i).getBytes(StandardCharsets.UTF_8);
        return result;
    }

    private static byte[] text(String s) {
        return (s == null ? "" : s).getBytes(StandardCharsets.UTF_8);
    }

    static List<String> discover(File profile, String name, String exe, String wmClass) throws IOException {
        byte[] result = discoverNative(NativeFiles.path(profile.getCanonicalFile()), text(name), text(exe), text(wmClass));
        if (result.length == 0) return java.util.Collections.emptyList();
        return java.util.Arrays.asList(new String(result, StandardCharsets.UTF_8).split("\0"));
    }

    private static native byte[] discoverNative(byte[] profile, byte[] name, byte[] exe, byte[] wmClass)
            throws IOException;

    static int backup(File profile, List<String> roots, File output, boolean skipUnchanged) throws IOException {
        return backupNative(NativeFiles.path(profile.getCanonicalFile()), encode(roots),
                NativeFiles.path(output), skipUnchanged);
    }

    static int restore(File profile, List<String> roots, File archive, File game) throws IOException {
        return restoreNative(NativeFiles.path(profile.getCanonicalFile()), encode(roots),
                NativeFiles.path(archive), NativeFiles.path(game));
    }

    public static void unpack(InputStream source, File destination, List<String> required) throws IOException {
        if (!destination.isDirectory() && !destination.mkdirs() && !destination.isDirectory())
            throw new IOException("Cannot create ZIP destination");
        if (required != null && required.isEmpty()) throw new IOException("Empty bundle layout");
        unpackNative(source, NativeFiles.path(destination.getCanonicalFile()), encode(required));
    }

    private static native int backupNative(byte[] profile, byte[][] roots, byte[] output,
            boolean skipUnchanged) throws IOException;
    private static native int restoreNative(byte[] profile, byte[][] roots, byte[] input,
            byte[] game) throws IOException;
    private static native void unpackNative(InputStream source, byte[] root, byte[][] required) throws IOException;
    public static native byte[] single(byte[] data, int expectedSize) throws IOException;
}
