package com.winlator.cmod.core;

/** Process identities and signal delivery stay together in libludashix11. */
final class GuestProcesses {
    static { System.loadLibrary("ludashix11"); }
    static final int PAUSE = 0, RESUME = 1, TERMINATE = 2, KILL = 3;

    static final int CACHE_SAVED = 1, CACHE_TIMEOUT = 2, CACHE_FAILED = 3;
    static native long session();
    static native int savePipelineCache(long session, Thread caller);
    static native void shutdown(long session);
    static native boolean daemon(int pid, byte[] executable, boolean stop);
    static native int controlSession(int action, int launcher, long session);
    static int control(int action, int launcher) { return controlSession(action, launcher, 0); }
    static native int[] pids();
    static native boolean running();
    private GuestProcesses() {}
}
