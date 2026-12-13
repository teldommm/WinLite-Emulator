package com.winlator.cmod.core;

/** Process identities and signal delivery stay together in libludashix11. */
final class GuestProcesses {
    static { System.loadLibrary("ludashix11"); }
    static final int PAUSE = 0, RESUME = 1, TERMINATE = 2, KILL = 3;

    static native long session();
    static native void shutdown(long session);
    static native boolean daemon(int pid, byte[] executable, boolean stop);
    static native int control(int action, int launcher);
    static native int[] pids();
    static native boolean running();
    private GuestProcesses() {}
}
