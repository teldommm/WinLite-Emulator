package com.winlator.cmod.math;

import java.util.Arrays;

/** One instance per source, confined to its input thread. */
public class MotionAccumulator {
    private final float[] state = new float[3]; // fractional X/Y and smoothed speed
    private long pixels;
    private static volatile Profile active;

    /** One foreground session. No input coordinates are retained. */
    public static final class Profile {
        private final long[] samples = new long[4096];
        private long calls;

        public void start() { active = this; }

        private synchronized void record(long ns) {
            if (active == this) samples[(int)(calls++ % samples.length)] = ns;
        }

        public synchronized String finish() {
            if (active == this) active = null;
            int n = (int)Math.min(calls, samples.length);
            long[] times = Arrays.copyOf(samples, n);
            Arrays.sort(times);
            String result = "MotionJNI calls=" + calls + " recent=" + n;
            if (n > 0) {
                for (int p : new int[]{50, 95, 99})
                    result += " p" + p + "_ns=" + times[(n*p-1)/100];
            }
            calls = 0;
            return result;
        }
    }

    public final void add(float dx, float dy) {
        move(dx, dy, 0, 0, 0, 0);
    }

    final void move(float dx, float dy, float rawX, float rawY, float dt, float density) {
        Profile profile = active;
        long start = profile == null ? 0 : System.nanoTime();
        pixels = NativeInput.motion(state, dx, dy, rawX, rawY, dt, density);
        if (profile != null) profile.record(System.nanoTime() - start);
    }

    public final int x() { return (int)(pixels >> 32); }
    public final int y() { return (int)pixels; }

    public final void reset() {
        state[0] = state[1] = state[2] = 0;
        pixels = 0;
    }
}
