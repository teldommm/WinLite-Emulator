package com.winlator.cmod.core;

import android.graphics.Bitmap;
import java.io.File;
import java.io.IOException;

public abstract class MSBitmap {
    static { System.loadLibrary("winlite_files"); }
    private static native void encode(byte[] path, Bitmap bitmap, int width, int height) throws IOException;

    public static boolean create(Bitmap bitmap, File file) {
        try {
            encode(NativeFiles.path(file), bitmap, bitmap.getWidth(), bitmap.getHeight());
            return true;
        } catch (IOException e) { return false; }
    }
}
