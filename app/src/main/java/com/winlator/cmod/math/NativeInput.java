package com.winlator.cmod.math;

/** Reusable caller-owned buffers. Both axes of a source always cross JNI together. */
public final class NativeInput {
    static { System.loadLibrary("ludashix11"); }
    private NativeInput() {}
    // Four axes followed by four device flat values and two triggers.
    public static native void physical(float[] axes, float dead);
    public static native long openTouch();
    public static native void closeTouch(long id);
    public static native boolean routeTouch(long id, int action, float[] layout, int elements,
            float[] points, int count, int[] output, int width, int height);
    public static native long openMouse();
    public static native void closeMouse(long handle);
    public static native boolean mouseSource(long handle, int index, float x, float y, long keys,
            float rx, float ry, float hx, float hy, float dead, float curve);
    public static native long mouseFrame(long handle, long nanos, float speed);
    // Output vector, snapped key axes and visual axes. Returns the up/right/down/left bit mask.
    public static native int stick(float[] out, float x, float y, float radius, float dead, float sensitivity,
                                   float cross, float curve, boolean gamepad);
    public static native int dpad(float[] out, float x, float y, float radius, float threshold, int held);
    public static native int directions(float x, float y, float threshold, int held);
    // Velocity followed by the response vector.
    public static native void trackpad(float[] state, float x, float y, float dt, float density,
                                       float fullSpeed, boolean decay);
    static native long motion(float[] state, float dx, float dy, float rawX, float rawY,
                              float dt, float density);
    public static native boolean anchor(float[] centre, float x, float y, float homeX, float homeY,
            float radius, float zone, int width, int height, float speed, float dtMs, boolean spawn);
    // A zero initial distance requests the current span.
    public static native float pinch(float dx, float dy, float distance, float scale, float min, float max);
    public static native boolean tap(float dx, float dy, float density, float slop, long elapsed, long timeout);
    public static native int tapAction(int count, boolean firstTap, boolean allTap, boolean enabled);
    public static final int PAD = 0, WHEEL = 1, DRAG = 2;
    public static final int PRESS = 1, SCROLL_UP = 2, SCROLL_DOWN = 3, RIGHT_TAP = 4,
            RELEASE = 5, MOVE_BASE = 32;
    public static native int screenGesture(long[] state, int action, int id, long time,
            float[] positions, int present, float density);
    public static native int scroll(float[] state, int source, float delta, float dx, float dy,
            float extent, float density);
    public static native float rangeScroll(float offset, float delta, float span, float slop);
    public static native int rangeIndex(float position, float size, int count);
}
