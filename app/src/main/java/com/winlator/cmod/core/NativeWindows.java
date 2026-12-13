package com.winlator.cmod.core;

import java.io.IOException;

public final class NativeWindows {
    static { System.loadLibrary("winlite_files"); }
    private NativeWindows() {}

    static native String[] readLink(byte[] file) throws IOException;
    static native void writeLink(byte[] file, String target, String args, String icon,
            int index, int size, int show) throws IOException;
    static native byte[] clipboardBytes(String text);
    static native String clipboardText(byte[] data);

    static final int NAME = 0, STEM = 1, DIRECTORY = 2;
    static native String pathPart(String path, int part);
    public static native String unix(String path);
    public static native String dos(String path);
    public static native String[] splitDrive(String path);
    static native String[] companion(String drive, String relative) throws IOException;
}
