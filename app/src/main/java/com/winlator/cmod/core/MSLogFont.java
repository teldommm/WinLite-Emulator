package com.winlator.cmod.core;

/** Wine WindowMetrics uses the fixed-width LOGFONTW record. */
final class MSLogFont {
    static { System.loadLibrary("winlite_files"); }
    private MSLogFont() {}

    static byte[] windowFont(int weight) {
        return serialize(-11, 0, 0, 0, weight, 0, 0, 0, 0, 0, 0, 0, 34, "Tahoma");
    }

    static native byte[] serialize(int height, int width, int escapement, int orientation, int weight,
            int italic, int underline, int strikeOut, int charset, int outPrecision, int clipPrecision,
            int quality, int pitchAndFamily, String face);
}
