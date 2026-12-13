package com.winlator.cmod.core;

import android.graphics.Bitmap;
import java.io.File;
import java.io.IOException;

public abstract class MSBitmap {
    static { System.loadLibrary("winlite_files"); }
    private static native int[] decode(byte[] path, int[] dimensions) throws IOException;
    private static native void encode(byte[] path, Bitmap bitmap, int width, int height) throws IOException;

    public static Bitmap open(File file) {
        try {
            int[] dimensions = new int[2];
            int[] pixels = decode(NativeFiles.path(file), dimensions);
            if (pixels == null) return null;
            Bitmap bitmap = Bitmap.createBitmap(dimensions[0], dimensions[1], Bitmap.Config.ARGB_8888);
            bitmap.setPixels(pixels, 0, dimensions[0], 0, 0, dimensions[0], dimensions[1]);
            return bitmap;
        } catch (IOException e) { return null; }
    }

    public static boolean create(Bitmap bitmap, File file) {
        try {
            encode(NativeFiles.path(file), bitmap, bitmap.getWidth(), bitmap.getHeight());
            return true;
        } catch (IOException e) { return false; }
    }
}
