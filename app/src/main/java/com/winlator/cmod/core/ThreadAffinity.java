package com.winlator.cmod.core;

/** Only lifecycle and power changes cross JNI. The native worker owns all periodic work. */
final class ThreadAffinity {
    private ThreadAffinity() {}

    static boolean load() {
        try {
            System.loadLibrary("ludashix11");
            return true;
        } catch (UnsatisfiedLinkError | SecurityException error) {
            return false;
        }
    }

    static native long create(int cpus);
    static native boolean hintsAvailable();
    static native void placement(long handle, boolean enabled);
    static native void hints(long handle, long display, boolean limited);
    static native void power(long handle, boolean limited);
    static native void stop(long handle);
    static native void destroy(long handle);
}
