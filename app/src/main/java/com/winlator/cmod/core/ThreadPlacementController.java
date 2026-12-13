package com.winlator.cmod.core;

/** Serializes lifecycle commands and transfers ownership once on release. */
public final class ThreadPlacementController {
    private long handle;

    public static ThreadPlacementController create() {
        if (!ThreadAffinity.load()) return null;
        long handle = ThreadAffinity.create(Runtime.getRuntime().availableProcessors());
        return handle == 0 ? null : new ThreadPlacementController(handle);
    }

    private ThreadPlacementController(long handle) {
        this.handle = handle;
    }

    public synchronized void start() {
        if (handle != 0) ThreadAffinity.placement(handle, true);
    }

    public synchronized void stop() {
        if (handle != 0) ThreadAffinity.placement(handle, false);
    }

    synchronized void setHints(long display, boolean limited) {
        if (handle != 0) ThreadAffinity.hints(handle, display, limited);
    }

    synchronized void setPowerLimited(boolean limited) {
        if (handle != 0) ThreadAffinity.power(handle, limited);
    }

    public synchronized void release() {
        final long owned = handle;
        if (owned == 0) return;
        handle = 0;
        ThreadAffinity.stop(owned);
        // Joining can wait for procfs or X11. Keep it off the UI thread when possible.
        try {
            new Thread(() -> ThreadAffinity.destroy(owned), "WinLiteGuestJoin").start();
        } catch (RuntimeException | Error failure) {
            ThreadAffinity.destroy(owned);
            throw failure;
        }
    }
}
