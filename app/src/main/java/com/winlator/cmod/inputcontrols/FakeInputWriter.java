package com.winlator.cmod.inputcontrols;

import android.util.Log;
import java.io.File;
import java.nio.charset.StandardCharsets;

/** One Java owner per slot. Both readers receive the same native snapshot. */
public final class FakeInputWriter {
    static { System.loadLibrary("winlator"); }
    private final int slot;
    private final DirectXInputSlots direct;
    private final GamepadState neutral = new GamepadState();
    private long writer;
    private boolean failed;

    public FakeInputWriter(String directory, int slot, DirectXInputSlots direct) {
        this.slot = slot;
        this.direct = direct;
        File dir = new File(directory);
        dir.mkdirs();
        writer = nativeCreate(new File(dir, "event" + slot).getAbsolutePath().getBytes(StandardCharsets.UTF_8));
        if (writer == 0) throw new OutOfMemoryError("Gamepad writer");
        reset();
    }

    public synchronized void reset() {
        writeGamepadState(neutral);
    }

    public synchronized void destroy() {
        if (writer == 0) return;
        synchronized (direct == null ? this : direct) {
            nativeDestroy(writer, direct == null ? 0 : direct.handleLocked(), slot);
        }
        writer = 0;
    }

    public void writeGamepadState(GamepadState state) {
        writeGamepadState(state, 1f);
    }

    public synchronized void writeGamepadState(GamepadState state, float speed) {
        if (writer == 0) return;
        int x = state.dpad[3] ? -1 : (state.dpad[1] ? 1 : 0);
        int y = state.dpad[0] ? -1 : (state.dpad[2] ? 1 : 0);
        boolean ok;
        synchronized (direct == null ? this : direct) {
            ok = nativeWrite(writer, direct == null ? 0 : direct.handleLocked(), slot,
                    state.buttons, state.thumbLX, state.thumbLY, state.thumbRX, state.thumbRY,
                    state.triggerL, state.triggerR, x, y, speed, ControlElement.STICK_DEAD_ZONE);
        }
        if (!ok && !failed) Log.w("FakeInputWriter", "Cannot write event" + slot);
        failed = !ok;
    }

    private static native long nativeCreate(byte[] path);
    private static native boolean nativeWrite(long writer, long direct, int slot, int buttons,
            float lx, float ly, float rx, float ry, float lt, float rt,
            int x, int y, float speed, float deadZone);
    private static native void nativeDestroy(long writer, long direct, int slot);
}
