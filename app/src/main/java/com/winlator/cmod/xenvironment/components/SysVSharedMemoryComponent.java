package com.winlator.cmod.xenvironment.components;

import com.winlator.cmod.xconnector.UnixSocketConfig;
import com.winlator.cmod.xenvironment.EnvironmentComponent;

/** One native SysV namespace for the lifetime of the guest environment. */
public final class SysVSharedMemoryComponent extends EnvironmentComponent {
    static { System.loadLibrary("ludashix11"); }

    public final UnixSocketConfig socketConfig;
    private long server;

    public SysVSharedMemoryComponent(UnixSocketConfig socketConfig) {
        this.socketConfig = socketConfig;
    }

    @Override
    public synchronized void start() {
        if (server == 0) server = nativeStart(socketConfig.path);
    }

    @Override
    public synchronized void stop() {
        if (server == 0) return;
        nativeStop(server);
        server = 0;
    }

    private static native long nativeStart(String path);
    private static native void nativeStop(long server);
}
