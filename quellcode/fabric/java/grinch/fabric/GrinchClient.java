package grinch.fabric;

import java.io.IOException;
import java.io.InputStream;
import java.nio.file.FileAlreadyExistsException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.HexFormat;
import java.util.Locale;
import net.fabricmc.api.ClientModInitializer;
import net.fabricmc.loader.api.FabricLoader;

public final class GrinchClient implements ClientModInitializer {
    private static final System.Logger LOG = System.getLogger("Grinch");
    private static final boolean WINDOWS = System.getProperty("os.name", "").toLowerCase(Locale.ROOT).startsWith("windows");
    private static final String LIB_NAME = WINDOWS ? "grinch-fabric-native.dll" : "libgrinch-fabric-native.so";
    private static final String LIB_RESOURCE = (WINDOWS ? "/native/windows-x86_64/" : "/native/linux-x86_64/") + LIB_NAME;
    // Order must match enum grinch::glfw::Fn in internal/glfw_api.h. The first RequiredCount (10)
    // are mandatory, the clipboard pair is optional.
    private static final String[] GLFW_FUNCTIONS = {
        "GetCurrentContext", "GetWindowSize", "GetFramebufferSize", "GetCursorPos",
        "SetKeyCallback", "SetCharCallback", "SetMouseButtonCallback", "SetScrollCallback",
        "SetCursorPosCallback", "GetProcAddress", "GetClipboardString", "SetClipboardString"
    };
    private static final int GLFW_REQUIRED = 10;
    private static final String VERSION = BuildInfo.VERSION;
    private static boolean active;
    private static long frames;
    private static long hudCalls;
    private static boolean mixinFired;
    private static int lastStatus = 99;

    private static void say(String message) {
        System.out.println("[Grinch " + VERSION + "] " + message);
    }

    private static boolean ready;

    @Override
    public void onInitializeClient() {
        try {
            startNative(true);
        } finally {
            Updater.gameStarted();
            drainUpdaterLog();
        }
    }

    /** Entry for grinch.inject: the game is already running and its classes are patched. */
    public static boolean startInjected() {
        startNative(false);
        return active;
    }

    private static void drainUpdaterLog() {
        for (String line; (line = Updater.pollLog()) != null; ) say(line);
    }

    // Which parts of the game's own drawing to leave out: Client::RenderFlag in core/client.h.
    public static final int NO_HURT_CAM = 1, NO_FIRE = 2, NO_PARTICLES = 4, NO_BACKGROUND_TINT = 8, SHORT_LOADING = 16,
        NO_SCOREBOARD = 32, NO_TITLE = 64, NO_HOTBAR_TEXT = 128, NO_ITEM_BOUNCE = 256, NO_SERVER_PACK = 512;
    private static volatile int renderFlags;
    private static volatile String[] aliases; // real, shown, real, shown ... or null

    public static boolean off(int flag) {
        return (renderFlags & flag) != 0;
    }

    /** Text the game is about to draw, with hidden player names replaced. */
    public static String mask(String text) {
        String[] names = aliases;
        if (names == null || text == null || text.length() < 2) return text;
        for (int i = 0; i + 1 < names.length; i += 2) {
            String real = names[i];
            int at = text.indexOf(real);
            if (at < 0) continue;
            StringBuilder out = new StringBuilder(text.length() + 16);
            int from = 0;
            for (; at >= 0; at = text.indexOf(real, at + real.length())) {
                int end = at + real.length();
                if (at > 0 && isNameChar(text.charAt(at - 1)) && !(at > 1 && text.charAt(at - 2) == '\u00a7')) continue;
                if (end < text.length() && isNameChar(text.charAt(end))) continue;
                out.append(text, from, at).append(names[i + 1]);
                from = end;
            }
            text = out.append(text, from, text.length()).toString();
        }
        return text;
    }

    private static boolean isNameChar(char c) {
        return c == '_' || c >= '0' && c <= '9' || c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z';
    }

    /** Answers a server's resource pack request without loading the pack. True: handled. */
    public static boolean refusePack(Object listener, java.util.UUID id) {
        if (!off(NO_SERVER_PACK)) return false;
        try {
            ClassLoader loader = GrinchClient.class.getClassLoader();
            Class<?> action = Class.forName("net.minecraft.class_2856$class_2857", true, loader);
            Class<?> reply = Class.forName("net.minecraft.class_2856", true, loader);
            java.lang.reflect.Method send = Class.forName("net.minecraft.class_8673", true, loader)
                .getMethod("method_52787", Class.forName("net.minecraft.class_2596", true, loader));
            for (String answer : new String[] {"field_13016", "field_47704", "field_13017"}) { // accepted, downloaded, loaded
                Object value = action.getField(answer).get(null);
                send.invoke(listener, reply.getConstructor(java.util.UUID.class, action).newInstance(id, value));
            }
            say("server resource pack skipped");
            return true;
        } catch (ReflectiveOperationException | RuntimeException e) {
            say("could not skip the server resource pack: " + e);
            return false;
        }
    }

    private static void afterFrame(int status) {
        drainUpdaterLog();
        if (status != 1) { renderFlags = 0; aliases = null; Ambience.off(); return; }
        renderFlags = nativeRenderFlags();
        aliases = nativeAliases();
        int[] now = new int[6];
        nativeAmbience(now);
        Ambience.update(now);
        String toast = Updater.pollToast();
        if (toast != null) nativeNotify(toast);
    }

    private static void startNative(boolean asMod) {
        say((asMod ? "onInitializeClient" : "injected") + ": os=" + System.getProperty("os.name") + " arch=" + System.getProperty("os.arch"));
        String os = System.getProperty("os.name", "").toLowerCase(Locale.ROOT);
        String arch = System.getProperty("os.arch", "").toLowerCase(Locale.ROOT);
        if (!(os.startsWith("linux") || WINDOWS) || !(arch.equals("amd64") || arch.equals("x86_64"))) {
            LOG.log(System.Logger.Level.WARNING, "Grinch requires 64-bit Java on Linux or Windows (x86_64).");
            say("unsupported system, Grinch stays off");
            return;
        }

        FabricLoader loader = FabricLoader.getInstance();
        try {
            Path nativeLibrary = materializeLibrary(loader.getConfigDir().resolve("grinch").resolve("native"));
            System.load(nativeLibrary.toString());
            ClassLoader gameLoader = GrinchClient.class.getClassLoader();
            nativeStart(gameLoader, resolveGlfwFunctions(gameLoader));
            active = true;
            if (asMod) installHudFallback(gameLoader);
            say("native library loaded from " + nativeLibrary + "; waiting for first frame");
            LOG.log(System.Logger.Level.INFO, "Grinch native library loaded. Waiting for the first Minecraft frame.");
        } catch (IOException | ReflectiveOperationException | LinkageError | RuntimeException e) {
            LOG.log(System.Logger.Level.ERROR, "Grinch could not start in this Minecraft profile.", e);
            say("START FAILED: " + e);
            e.printStackTrace();
        }
    }

    public static void beforePresent() {
        if (!active) return;
        try {
            mixinFired = true;
            if (frames++ == 0) say("first render frame reached the native presenter");
            int status = nativeFrame();
            afterFrame(status);
            if (status != lastStatus) { lastStatus = status; say("presenter status = " + status + " (1 ready, 0 waiting, -1 failed) after " + frames + " frames"); }
            if (status == 1 && !ready) {
                ready = true;
                LOG.log(System.Logger.Level.INFO, "Grinch is ready. Right Shift opens the menu by default.");
            } else if (status < 0) {
                LOG.log(System.Logger.Level.ERROR, "Grinch could not initialize the game adapter or OpenGL presenter.");
                stop();
            }
        } catch (LinkageError | RuntimeException e) {
            LOG.log(System.Logger.Level.ERROR, "Grinch stopped after a rendering error.", e);
            say("RENDER ERROR: " + e);
            e.printStackTrace();
            stop();
        }
    }

    private static void installHudFallback(ClassLoader loader) {
        try {
            Class<?> callback = Class.forName("net.fabricmc.fabric.api.client.rendering.v1.HudRenderCallback", true, loader);
            Object event = callback.getField("EVENT").get(null);
            Object proxy = java.lang.reflect.Proxy.newProxyInstance(loader, new Class<?>[] {callback}, (self, method, args) -> {
                if (method.getName().equals("onHudRender")) {
                    hudCalls++;
                    if (!mixinFired && hudCalls == 60) say("render mixin never fired after 60 HUD frames: switching to HUD fallback");
                    if (!mixinFired && hudCalls > 60) renderFallback();
                    return null;
                }
                if (method.getName().equals("hashCode")) return System.identityHashCode(self);
                if (method.getName().equals("equals")) return self == args[0];
                if (method.getName().equals("toString")) return "GrinchHudFallback";
                return null;
            });
            Class<?> eventClass = Class.forName("net.fabricmc.fabric.api.event.Event", true, loader);
            eventClass.getMethod("register", Object.class).invoke(event, proxy);
            say("HUD fallback hook registered");
        } catch (ReflectiveOperationException | RuntimeException e) {
            say("HUD fallback unavailable: " + e);
        }
    }

    private static void renderFallback() {
        if (!active) return;
        try {
            int status = nativeFrame();
            afterFrame(status);
            if (status != lastStatus) { lastStatus = status; say("presenter status (fallback) = " + status); }
            if (status < 0) stop();
        } catch (LinkageError | RuntimeException e) {
            say("RENDER ERROR (fallback): " + e);
            e.printStackTrace();
            stop();
        }
    }

    public static void stop() {
        if (!active) return;
        active = false;
        ready = false;
        renderFlags = 0;
        aliases = null;
        Ambience.off();
        try {
            nativeStop();
        } catch (LinkageError | RuntimeException e) {
            LOG.log(System.Logger.Level.ERROR, "Grinch could not finish shutdown.", e);
        }
    }

    public static void cameraUpdated(Object camera) {
        if (ready) nativeCameraUpdated(camera);
    }

    public static void bucketEmptied(int x, int y, int z) {
        if (ready) nativeBucketEmptied(x, y, z);
    }

    public static boolean hideChat(boolean focused) {
        return ready && nativeHideChat(focused);
    }

    public static boolean turnCamera(Object entity, double dx, double dy) {
        return ready && nativeTurnCamera(entity, dx, dy);
    }

    /**
     * Minecraft reaches GLFW through LWJGL, which keeps its own private copy of libglfw. Ask LWJGL
     * for the addresses it resolved, so the native side drives the very same GLFW instance.
     */
    private static long[] resolveGlfwFunctions(ClassLoader loader) throws ReflectiveOperationException {
        Class<?> functions = Class.forName("org.lwjgl.glfw.GLFW$Functions", true, loader);
        long[] addresses = new long[GLFW_FUNCTIONS.length];
        for (int i = 0; i < addresses.length; i++) {
            try {
                addresses[i] = functions.getField(GLFW_FUNCTIONS[i]).getLong(null);
            } catch (NoSuchFieldException e) {
                if (i < GLFW_REQUIRED) throw e;
                addresses[i] = 0L; // optional (clipboard)
            }
        }
        return addresses;
    }

    private static Path materializeLibrary(Path cache) throws IOException {
        byte[] bundledLib;
        try (InputStream in = GrinchClient.class.getResourceAsStream(LIB_RESOURCE)) {
            if (in == null) throw new IOException("Missing bundled library " + LIB_RESOURCE);
            bundledLib = in.readAllBytes();
        }
        byte[] hash = sha256(bundledLib);
        Path directory = cache.toAbsolutePath().resolve(HexFormat.of().formatHex(hash));
        Files.createDirectories(directory);
        Path dll = directory.resolve(LIB_NAME);
        if (!Files.exists(dll)) {
            Path staged = Files.createTempFile(directory, "grinch-native-", ".tmp");
            try {
                Files.write(staged, bundledLib);
                try {
                    Files.move(staged, dll);
                } catch (FileAlreadyExistsException e) {
                    // Another instance populated this digest's cache first.
                    // The contents are verified before loading below.
                }
            } finally {
                Files.deleteIfExists(staged);
            }
        }
        if (!MessageDigest.isEqual(hash, sha256(Files.readAllBytes(dll)))) {
            throw new IOException("Grinch's cached library is damaged. Remove " + dll + " and restart Minecraft.");
        }
        return dll;
    }

    private static byte[] sha256(byte[] bytes) {
        try {
            return MessageDigest.getInstance("SHA-256").digest(bytes);
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException("SHA-256 is unavailable.", e);
        }
    }

    private static native void nativeStart(ClassLoader loader, long[] glfwFunctions);
    private static native int nativeFrame();
    private static native void nativeNotify(String message);
    private static native void nativeCameraUpdated(Object camera);
    private static native void nativeBucketEmptied(int x, int y, int z);
    private static native boolean nativeTurnCamera(Object entity, double dx, double dy);
    private static native boolean nativeHideChat(boolean focused);
    private static native int nativeRenderFlags();
    private static native String[] nativeAliases();
    private static native void nativeAmbience(int[] out);
    private static native void nativeStop();
}
