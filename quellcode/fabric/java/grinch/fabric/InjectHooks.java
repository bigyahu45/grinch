package grinch.fabric;

import net.minecraft.class_2338;
import net.minecraft.class_2720;

/** What the mixins do, callable from game code that was patched after the start (see grinch.inject). */
public final class InjectHooks {
    private InjectHooks() {}

    // the camera or the block position of the patched method running on this thread
    private static final ThreadLocal<Object> KEPT = new ThreadLocal<>();

    public static void keep(Object o) {
        KEPT.set(o);
    }

    public static void camera() {
        GrinchClient.cameraUpdated(KEPT.get());
    }

    public static void fog() {
        Ambience.fog(KEPT.get());
    }

    public static void sky() {
        Ambience.sky(KEPT.get());
    }

    // stack order of a patched "return time": the time, then the level
    public static long dayTime(long real, Object level) {
        return Ambience.dayTime(level, real);
    }

    public static void bucket(boolean emptied) {
        if (!emptied || !(KEPT.get() instanceof class_2338 p)) return;
        GrinchClient.bucketEmptied(p.method_10263(), p.method_10264(), p.method_10260());
    }

    public static boolean pack(Object listener, Object packet) {
        return GrinchClient.refusePack(listener, ((class_2720) packet).comp_2158());
    }
}
