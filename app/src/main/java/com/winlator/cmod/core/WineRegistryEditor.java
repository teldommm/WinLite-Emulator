package com.winlator.cmod.core;

import com.winlator.cmod.components.offline.WineRegistryFile;
import java.io.Closeable;
import java.io.File;
import java.io.IOException;
import java.io.UncheckedIOException;

/** One indexed snapshot and one atomic commit per editor lifetime. */
public final class WineRegistryEditor implements Closeable {
    private final WineRegistryFile registry;
    private boolean create = true;
    private boolean closed;

    public WineRegistryEditor(File file) {
        try {
            registry = new WineRegistryFile(file, true);
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    public void setCreateKeyIfNotExist(boolean enabled) { create = enabled; }

    public String getStringValue(String key, String name) { return getStringValue(key, name, null); }

    public String getStringValue(String key, String name, String fallback) {
        String line = registry.get(key, name);
        String value = line == null ? null : WineRegistryFile.stringOf(line);
        return value == null ? fallback : value;
    }

    public void setStringValue(String key, String name, String value) {
        registry.set(key, name, "sz", value == null ? "" : value, create);
    }

    public Integer getDwordValue(String key, String name) { return getDwordValue(key, name, null); }

    public Integer getDwordValue(String key, String name, Integer fallback) {
        String line = registry.get(key, name);
        if (line == null) return fallback;
        int split = line.lastIndexOf('=');
        if (split < 0 || !line.regionMatches(true, split + 1, "dword:", 0, 6)) return fallback;
        try {
            return Integer.parseUnsignedInt(line.substring(split + 7).trim(), 16);
        } catch (NumberFormatException ignored) {
            return fallback;
        }
    }

    public void setDwordValue(String key, String name, int value) {
        registry.set(key, name, "dword", value, create);
    }

    public void setHexValue(String key, String name, String value) {
        registry.set(key, name, "binary", value, create);
    }

    public void setHexValue(String key, String name, byte[] bytes) {
        char[] hex = new char[bytes.length * 2];
        for (int i=0; i<bytes.length; i++) {
            hex[2*i] = Character.forDigit((bytes[i] & 255) >>> 4, 16);
            hex[2*i+1] = Character.forDigit(bytes[i] & 15, 16);
        }
        setHexValue(key, name, new String(hex));
    }

    public void removeValue(String key, String name) { registry.put(key, name, null); }
    public boolean removeKey(String key) { return removeKey(key, false); }
    public boolean removeKey(String key, boolean tree) { return registry.removeKey(key, tree); }

    @Override public synchronized void close() {
        if (closed) return;
        closed = true;
        try {
            registry.save();
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        } finally {
            registry.close();
        }
    }
}
