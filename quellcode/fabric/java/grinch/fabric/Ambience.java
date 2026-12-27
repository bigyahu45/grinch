package grinch.fabric;

import net.minecraft.class_12076;
import net.minecraft.class_638;
import net.minecraft.class_7285;

/**
 * The Ambience module inside the game's own rendering: fog distance and color, sky color, time of day.
 * Only the open-air fog is touched, so water, lava, powder snow and blindness look as always. Every part
 * fades in and out. Nothing is written back: the real time and the server's world stay what they are.
 */
public final class Ambience {
    private Ambience() {}

    private static final int FOG = 0, SKY = 1, TIME = 2, HORIZON = 3;
    private static final double FADE_MS = 500;

    /** One frame's values, swapped as a whole: the server thread asks for the time, too. */
    private record State(float start, float end, int fog, int sky, int time, float[] mix) {}

    private static volatile State state;
    private static final double[] raw = new double[4]; // 0 off .. 1 on, render thread only
    private static long last;

    /** parts (1 fog, 2 sky, 4 time, 8 horizon), start, end, fog color, sky color, time: Client::ambience. */
    static void update(int[] v) {
        long now = System.nanoTime();
        double step = last == 0 ? 0 : Math.min(100, (now - last) / 1e6) / FADE_MS;
        last = now;
        State old = state;
        if (v[0] == 0 && old == null) return;
        float[] mix = new float[4];
        boolean any = false;
        for (int i = 0; i < 4; i++) {
            raw[i] = Math.clamp(raw[i] + ((v[0] >> i & 1) != 0 ? step : -step), 0.0, 1.0);
            mix[i] = (float) (raw[i] * raw[i] * (3 - 2 * raw[i]));
            any |= raw[i] > 0;
        }
        if (v[0] == 0) { // switched off: fade out with the values it had
            state = any && old != null ? new State(old.start, old.end, old.fog, old.sky, old.time, mix) : null;
            return;
        }
        state = new State(v[1], v[2], v[3], v[4], v[5], mix);
    }

    static void off() {
        state = null;
        java.util.Arrays.fill(raw, 0);
    }

    public static void fog(Object data) {
        State s = state;
        if (s == null || !(data instanceof class_7285 f)) return;
        float k = s.mix[FOG], h = s.mix[HORIZON];
        if (k > 0) {
            f.field_60582 = lerp(k, f.field_60582, s.start);
            // a clear day's fog ends far beyond what is drawn: fade from the visible range
            f.field_60584 = lerp(k, Math.min(f.field_60584, 512), s.end);
        }
        if (h > 0) { // sky and clouds go into the fog where the land does
            f.field_60099 = lerp(h, Math.min(f.field_60099, 512), s.end);
            f.field_60100 = lerp(h, Math.min(f.field_60100, 1024), s.end * 1.5f);
        }
    }

    public static int fogColor(int argb) {
        State s = state;
        return s == null ? argb : mix(s.mix[FOG], argb, s.fog);
    }

    public static void sky(Object sky) {
        State s = state;
        if (s == null || !(sky instanceof class_12076 r)) return;
        r.field_63097 = mix(s.mix[SKY], r.field_63097, s.sky);
        // the orange band of sunrise and sunset fades by its alpha
        int band = r.field_63095;
        r.field_63095 = Math.round((band >>> 24) * (1 - s.mix[HORIZON])) << 24 | band & 0xFFFFFF;
    }

    /** Level.getDayTime, for the client's level only: the integrated server keeps its own time. */
    public static long dayTime(Object level, long real) {
        State s = state;
        if (s == null || s.mix[TIME] <= 0 || !(level instanceof class_638)) return real;
        long day = Math.floorMod(real, 24000L), diff = s.time - day;
        if (diff > 12000) diff -= 24000; else if (diff < -12000) diff += 24000; // the short way round
        return s.mix[TIME] >= 1 ? real - day + s.time : real + Math.round(diff * (double) s.mix[TIME]);
    }

    private static float lerp(float k, float a, float b) {
        return a + (b - a) * k;
    }

    static int mix(float k, int a, int b) {
        int out = 0xFF000000;
        for (int sh = 0; sh < 24; sh += 8) out |= Math.round(lerp(k, a >> sh & 255, b >> sh & 255)) << sh;
        return out;
    }
}
