package com.winlator.cmod.components.offline;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.io.Closeable;
import java.util.List;

/** Ordered Wine registry snapshot. Explicit save lets failed component installs discard edits. */
public final class WineRegistryFile implements Closeable {
    static { System.loadLibrary("winlite_files"); }
    private long handle;

    public WineRegistryFile(File path) throws IOException { this(path, false); }

    public WineRegistryFile(File path, boolean allowMissing) throws IOException {
        handle = nativeOpen(path.getAbsolutePath().getBytes(StandardCharsets.UTF_8), allowMissing);
    }

    private long openHandle() {
        if (handle == 0) throw new IllegalStateException("Registry is closed");
        return handle;
    }

    @Override public synchronized void close() {
        if (handle != 0) nativeClose(handle);
        handle = 0;
    }

    public synchronized void save() throws IOException { nativeSave(openHandle(), false); }
    public synchronized String get(String key, String name) { return nativeGet(openHandle(), key, name); }
    public synchronized boolean put(String key, String name, String raw) {
        return nativePut(openHandle(), key, name, raw, true);
    }
    public synchronized boolean set(String key, String name, String kind, Object data, boolean create) {
        String line = valueLine(name == null ? "" : name, kind, data);
        if (line == null) throw new IllegalArgumentException("Invalid registry type");
        return nativePut(openHandle(), key, name, line, create);
    }
    public synchronized boolean removeKeyIfEmpty(String key) { return nativeKey(openHandle(), key, 1); }
    public synchronized boolean removeKey(String key, boolean tree) {
        return nativeKey(openHandle(), key, tree ? 3 : 2);
    }
    public interface Journal {
        void prepare(String[] changes) throws IOException;
    }

    /** Persist the undo data before publishing a single hive. Any failure discards staged edits. */
    public static void transact(File file, List<RegValue> edits, Journal journal) throws IOException {
        if (edits.isEmpty()) return;
        String[] batch = new String[Math.multiplyExact(edits.size(), 3)];
        int i = 0;
        for (RegValue edit : edits) {
            if (!edits.get(0).hive.equals(edit.hive)) throw new IllegalArgumentException("Mixed hives");
            batch[i++] = edit.key;
            batch[i++] = edit.type.equals("key") ? null : edit.name;
            String line = null;
            if (!edit.type.equals("key") && !edit.type.equals("delete")) {
                line = valueLine(edit.name, edit.type, edit.data);
                if (line == null) throw new IllegalArgumentException("Invalid transaction value type");
            }
            batch[i++] = line;
        }
        try (WineRegistryFile hive = new WineRegistryFile(file)) {
            String[] changes = nativeStage(hive.openHandle(), batch);
            journal.prepare(changes);
            nativeSave(hive.openHandle(), true);
        }
    }

    private static native String[] nativeStage(long handle, String[] edits) throws IOException;
    private static native long nativeOpen(byte[] path, boolean allowMissing) throws IOException;
    private static native void nativeClose(long handle);
    private static native void nativeSave(long handle, boolean claimed) throws IOException;
    private static native String nativeGet(long handle, String key, String name);
    private static native boolean nativePut(long handle, String key, String name, String line, boolean create);
    private static native boolean nativeKey(long handle, String key, int op);

    private static native String formatValue(String name, String kind, String data, byte[] binary, long number);
    public static native String stringOf(String line);
    public static native long dwordOf(String line);

    // Adapt heterogeneous catalog data to typed JNI arguments.
    private static String valueLine(String name, String kind, Object data) {
        if ("dword".equals(kind)) {
            long value = data instanceof Number ? ((Number) data).longValue()
                    : Long.parseLong(String.valueOf(data).trim());
            return formatValue(name, kind, null, null, value);
        }
        if ("binary".equals(kind) && data instanceof byte[])
            return formatValue(name, kind, null, (byte[]) data, 0);
        if ("multi_sz".equals(kind) && data instanceof List) {
            List<?> items = (List<?>) data;
            String[] values = new String[items.size()];
            for (int i = 0; i < values.length; i++) values[i] = String.valueOf(items.get(i));
            return multiValue(name, values);
        }
        return formatValue(name, kind, String.valueOf(data), null, 0);
    }

    private static native String multiValue(String name, String[] values);
}
