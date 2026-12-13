package com.winlator.cmod.core;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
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
        scan(NativeFiles.path(root), limit, millis, cancel, totals);
        return new Size(totals);
    }

    public static long transferSize(File root, BooleanSupplier cancel) throws IOException {
        Size size = measure(root, 0, 0, cancel);
        if (size.partial) throw new IOException("Incomplete scan or unsupported file in " + root);
        return size.bytes;
    }

    public static List<String> executables(File root) {
        byte[] paths = scan(NativeFiles.path(root), 0, 0, null, null);
        ArrayList<String> result = new ArrayList<>();
        for (int i = 0, start = 0; i < paths.length; i++) {
            if (paths[i] != 0) continue;
            result.add(new String(paths, start, i - start, StandardCharsets.UTF_8));
            start = i + 1;
        }
        result.sort(null);
        return result;
    }

    private static native byte[] snapshot(byte[] root, boolean hideDots, boolean foldersOnly) throws IOException;
    private static native byte[] scan(byte[] root, int limit, long ms, BooleanSupplier cancel, long[] totals);
}
