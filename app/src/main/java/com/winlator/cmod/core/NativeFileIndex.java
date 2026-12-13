package com.winlator.cmod.core;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.function.BooleanSupplier;

public final class NativeFileIndex {
    static { System.loadLibrary("winlite_files"); }
    private NativeFileIndex() {}

    public interface Visitor {
        void entry(String name, boolean folder, long size, long modified);
    }

    public static void list(File dir, boolean hideDots, boolean foldersOnly, Visitor visitor) {
        byte[] data;
        try { data = snapshot(NativeFiles.path(dir), hideDots, foldersOnly); }
        catch (IOException unavailable) { return; }
        ByteBuffer rows = ByteBuffer.wrap(data).order(ByteOrder.nativeOrder());
        while (rows.hasRemaining()) {
            long size = rows.getLong(), modified = rows.getLong();
            int length = rows.getShort() & 65535;
            boolean folder = rows.get() != 0;
            String name = new String(data, rows.position(), length, StandardCharsets.UTF_8);
            rows.position(rows.position() + length);
            visitor.entry(name, folder, size, modified);
        }
    }

    public static final class Size {
        public final long bytes;
        public final boolean partial;
        private Size(long[] totals) {
            bytes = totals[0];
            partial = totals[1] != 0;
        }
    }

    public static Size measure(File root, int limit, long millis, BooleanSupplier cancel) {
        long[] totals = new long[2];
        scan(NativeFiles.path(root), limit, millis, cancel, totals, false);
        return new Size(totals);
    }

    public static long transferSize(File root, BooleanSupplier cancel) throws IOException {
        Size size = measure(root, 0, 0, cancel);
        if (size.partial) throw new IOException("Incomplete scan or unsupported file in " + root);
        return size.bytes;
    }

    public static List<String> executables(File root) {
        List<String> result = decode(scan(NativeFiles.path(root), 0, 0, null, null, false));
        result.sort(null);
        return result;
    }

    private static List<String> decode(byte[] paths) {
        ArrayList<String> result = new ArrayList<>();
        for (int i = 0, start = 0; i < paths.length; i++) {
            if (paths[i] != 0) continue;
            result.add(new String(paths, start, i - start, StandardCharsets.UTF_8));
            start = i + 1;
        }
        return result;
    }

    private static final int NAMES = 0, FOLDERS = 1, REGULAR = 2, PROFILES = 3,
            RUNTIMES = 4, ANY_ENTRY = 5;

    private static File[] files(File root, List<String> paths) {
        File[] result = new File[paths.size()];
        for (int i = 0; i < paths.size(); i++) result[i] = new File(root, paths.get(i));
        return result;
    }

    private static List<String> names(File dir, int mode, String filter) throws IOException {
        return decode(select(NativeFiles.path(dir), mode, filter.getBytes(StandardCharsets.UTF_8)));
    }

    // Preserve the distinction between an unreadable directory and an empty one.
    private static File[] entries(File dir, int mode, String suffix) {
        try { return files(dir, names(dir, mode, suffix)); }
        catch (IOException unavailable) { return null; }
    }

    public static File[] entries(File dir) { return entries(dir, NAMES, ""); }
    public static File[] folders(File dir) { return entries(dir, FOLDERS, ""); }
    public static File[] regular(File dir) { return entries(dir, REGULAR, ""); }
    public static File[] endingIn(File dir, String suffix) { return entries(dir, NAMES, suffix); }
    public static File[] profiles(File dir, String file) { return entries(dir, PROFILES, file); }

    public static List<String> names(File dir) {
        try { return names(dir, NAMES, ""); }
        catch (IOException unavailable) { return null; }
    }

    static boolean populated(File dir) {
        try { return !names(dir, ANY_ENTRY, "").isEmpty(); }
        catch (IOException unavailable) { return false; }
    }

    static List<String> runtimes(File dir, String prefix) {
        try { return names(dir, RUNTIMES, prefix); }
        catch (IOException unavailable) { return new ArrayList<>(); }
    }

    public static List<File> walkFiles(File root) {
        List<String> paths = decode(scan(NativeFiles.path(root), 0, 0, null, null, true));
        paths.sort(null);
        return new ArrayList<>(java.util.Arrays.asList(files(root, paths)));
    }

    private static boolean matchesUnicode(byte[] name, String query) {
        return new String(name, StandardCharsets.UTF_8).toLowerCase(Locale.ROOT).contains(query);
    }

    static File[] documents(File root, String query) throws IOException {
        String needle = query.toLowerCase(Locale.ROOT);
        return files(root, decode(search(NativeFiles.path(root),
                needle.getBytes(StandardCharsets.UTF_8), needle)));
    }

    static String[] runtime(String identifier) {
        byte[] parts = runtimeParts(identifier.getBytes(StandardCharsets.UTF_8));
        return parts == null ? null : decode(parts).toArray(new String[0]);
    }

    private static native byte[] runtimeParts(byte[] identifier);
    private static native byte[] search(byte[] dir, byte[] query, String needle) throws IOException;
    private static native byte[] select(byte[] dir, int mode, byte[] filter) throws IOException;
    private static native byte[] snapshot(byte[] root, boolean hideDots, boolean foldersOnly) throws IOException;
    private static native byte[] scan(byte[] root, int limit, long ms, BooleanSupplier cancel, long[] totals, boolean allFiles);
}
