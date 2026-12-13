package com.winlator.cmod.core;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;
import java.util.function.Predicate;

/** JNI boundary for the TAR engine. Each invocation owns its native reader or writer. */
final class NativeArchive {
    static { System.loadLibrary("winlite_files"); }
    static final int TAR = 0, XZ = 1, ZSTD = 2;
    static final int NO_LINKS = 0, INTERNAL_LINKS = 1, BUNDLED_LINKS = 2;
    private static byte[] encode(String text) { return text.getBytes(StandardCharsets.UTF_8); }
    private final Path root;
    private final OnExtractFileListener listener;
    private final Predicate<File> filter;

    private NativeArchive(Path root, OnExtractFileListener listener, Predicate<File> filter) {
        this.root = root;
        this.listener = listener;
        this.filter = filter;
    }

    private byte[] map(byte[] name, long size) throws IOException {
        File file = root.resolve(new String(name, StandardCharsets.UTF_8)).toFile();
        File mapped = listener.onExtractFile(file, size);
        if (mapped == null) return null;
        if (mapped == file) return name;
        Path target = mapped.toPath().toAbsolutePath().normalize();
        if (!target.startsWith(root)) throw new IOException("Destination outside extraction root");
        return encode(root.relativize(target).toString());
    }

    private boolean include(byte[] name) {
        return filter.test(new File(new String(name, StandardCharsets.UTF_8)));
    }

    static void extract(InputStream source, File destination, int codec, int links,
                        OnExtractFileListener listener) throws IOException {
        if (!destination.isDirectory() && !destination.mkdirs() && !destination.isDirectory())
            throw new IOException("Cannot create extraction directory");
        Path root = destination.toPath().toAbsolutePath().normalize();
        NativeArchive bridge = new NativeArchive(root, listener, null);
        bridge.read(source, encode(root.toString()), codec, links, listener != null);
    }

    static void create(File[] files, File output, int codec, int level, Predicate<File> filter) throws IOException {
        byte[][] sources = new byte[files.length][];
        for (int i=0; i<files.length; i++) sources[i] = encode(files[i].getAbsolutePath());
        new NativeArchive(null, null, filter).write(sources, encode(output.getAbsolutePath()), codec, level, filter != null);
    }
    private native void read(InputStream source, byte[] root, int codec, int links, boolean map) throws IOException;
    private native void write(byte[][] files, byte[] target, int codec, int level, boolean filter) throws IOException;
}
