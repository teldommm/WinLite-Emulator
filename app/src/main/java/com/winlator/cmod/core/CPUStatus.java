package com.winlator.cmod.core;

/** A missing counter or an unprimed baseline is not a CPU frequency estimate. */
public final class CPUStatus {
    private CPUStatus() {}

    public static String panelLabel(long[] values) {
        int percent = (int) values[NativeMetrics.USAGE];
        long mhz = values[NativeMetrics.MHZ];
        return percent < 0 && mhz > 0 ? mhz + " MHz" : label(percent);
    }

    public static String label(int percent) {
        return percent >= 0 && percent <= 100 ? percent + "%" : "N/A";
    }
}
