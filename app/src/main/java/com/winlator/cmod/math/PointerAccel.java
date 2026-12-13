package com.winlator.cmod.math;

/** Screen coordinates determine gain. Cursor coordinates carry the user's speed setting. */
public final class PointerAccel extends MotionAccumulator {
    private long lastTimeMs = -1;

    public void begin(long timeMs) {
        reset();
        lastTimeMs = timeMs;
    }

    public void add(float dx, float dy, float rawX, float rawY, long timeMs, float density) {
        float dt = lastTimeMs < 0 ? 1f / 60f : (timeMs - lastTimeMs) / 1000f;
        lastTimeMs = timeMs;
        move(dx, dy, rawX, rawY, dt, density > 0 ? density : 1f);
    }
}
