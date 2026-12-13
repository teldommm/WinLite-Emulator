package com.winlator.cmod.components.offline;

import java.io.File;
import java.io.IOException;
import static java.nio.charset.StandardCharsets.UTF_8;

/** Wine prefix names use Windows case matching. Install replaces a final link without following it. */
public final class PrefixPlacer {
    static { System.loadLibrary("winlite_files"); }
    private PrefixPlacer() {}

    private static byte[] path(File file) { return file.getAbsolutePath().getBytes(UTF_8); }
    private static boolean sameName(byte[] a, byte[] b) {
        return new String(a, UTF_8).equalsIgnoreCase(new String(b, UTF_8));
    }

    private static native byte[] resolvePath(byte[] root, byte[] relative) throws IOException;
    private static native boolean install(byte[] source, byte[] target) throws IOException;
    public static native void backup(byte[] source, byte[] target) throws IOException;
    public static native boolean rollback(byte[] target, byte[] backup, byte[] link,
            long size, byte[] sha256, long mtime) throws IOException;

    public static File resolve(File prefix, String rel) throws IOException {
        return new File(new String(resolvePath(path(prefix), rel.getBytes(UTF_8)), UTF_8));
    }

    public static boolean placeOne(File src, File prefix, String rel) throws IOException {
        return placeResolved(src, resolve(prefix, rel));
    }

    public static boolean placeResolved(File src, File target) throws IOException {
        return install(path(src), path(target));
    }
}
