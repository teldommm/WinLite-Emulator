package com.winlator.cmod.container;

public final class NativeShortcut {
    static { System.loadLibrary("winlite_files"); }
    private NativeShortcut() {}

    // Decoded command, icon, WM class, name, container ID, then alternating Extra Data keys and values.
    static native String[] parse(String text);
    static native String save(String text, String[] pairs) throws java.io.IOException;
    static native String relocate(String text, int id);
    static native String replaceTarget(String text, String executable);
    public static native String create(String name, String prefix, String target, String args,
            String icon, int containerId, boolean notify);
    static native String target(String command);
    static native String filename(String command);
    static native String launch(String command, String extraArgs);
}
