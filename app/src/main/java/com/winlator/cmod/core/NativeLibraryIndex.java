package com.winlator.cmod.core;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.function.BiConsumer;

public final class NativeLibraryIndex {
    static { System.loadLibrary("winlite_files"); }
    private NativeLibraryIndex() {}
    private static final int CONTAINERS = 0, DESKTOP = 1, INSTALLED = 2, STEAM_SHORTCUT = 3;

    private static native void scan(byte[] folder, int kind, byte[] filter, boolean strict,
                                    BiConsumer<byte[], byte[]> visitor) throws IOException;

    private static void visit(File dir, int kind, String filter, boolean strict,
                              BiConsumer<File, String> visitor) {
        try {
            scan(NativeFiles.path(dir), kind, filter.getBytes(StandardCharsets.UTF_8), strict,
                    (name, data) -> visitor.accept(new File(dir, new String(name, StandardCharsets.UTF_8)),
                            data == null ? null : new String(data, StandardCharsets.UTF_8)));
        } catch (IOException e) {
            if (strict) throw new IllegalStateException("Cannot verify Steam installations", e);
            android.util.Log.w("LibraryIndex", "Cannot scan " + dir, e);
        }
    }

    public static void containers(File home, String user, BiConsumer<File, String> visitor) {
        visit(home, CONTAINERS, user + "-", false, visitor);
    }

    /** Null content denotes an unconverted Windows shortcut. */
    public static void desktop(File dir, BiConsumer<File, String> visitor) {
        visit(dir, DESKTOP, "", false, visitor);
    }

    public static void installed(File filesDir, boolean strict, BiConsumer<Integer, String> visitor) {
        visit(new File(filesDir, "steam-library"), INSTALLED, "", strict, (file, data) -> {
            String name = file.getName();
            visitor.accept(Integer.parseInt(name.substring(0, name.length() - 5)), data);
        });
    }

    public static File steamShortcut(File dir, int appId) {
        File[] result = new File[1];
        visit(dir, STEAM_SHORTCUT, "steamAppId=" + appId, false, (file, data) -> result[0] = file);
        return result[0];
    }
}
