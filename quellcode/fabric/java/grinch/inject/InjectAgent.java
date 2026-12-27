package grinch.inject;

import java.io.IOException;
import java.lang.instrument.Instrumentation;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

/**
 * Starts Grinch in a Minecraft that is already running. Grinch.exe has the JVM load this JAR as a Java
 * agent; mixins only apply while the game starts, so {@link GamePatcher} puts the same calls into the
 * loaded classes. args = file for the result: "OK ..." or "FEHLER ...".
 */
public final class InjectAgent {
    private InjectAgent() {}

    public static void agentmain(String args, Instrumentation inst) {
        String result;
        try {
            result = "OK " + start(inst);
        } catch (Problem e) {
            result = "FEHLER " + e.getMessage();
        } catch (Throwable e) {
            e.printStackTrace();
            result = "FEHLER " + e;
        }
        System.out.println("[Grinch] inject: " + result);
        if (args == null || args.isEmpty()) return;
        try {
            Path file = Path.of(args), staged = Path.of(args + ".tmp");
            Files.writeString(staged, result);
            Files.move(staged, file, java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        } catch (IOException | RuntimeException e) {
            e.printStackTrace();
        }
    }

    private static final class Problem extends Exception {
        Problem(String message) { super(message); }
    }

    private static synchronized String start(Instrumentation inst) throws Exception {
        Class<?> launcherBase = fabricLauncher();
        Object launcher = launcherBase.getMethod("getLauncher").invoke(null);
        if (launcher == null) throw new Problem("Minecraft startet noch. Bitte im Hauptmenü noch einmal versuchen.");
        Class<?> launcherType = Class.forName("net.fabricmc.loader.impl.launch.FabricLauncher", true, launcherBase.getClassLoader());
        ClassLoader game = (ClassLoader) launcherType.getMethod("getTargetClassLoader").invoke(launcher);

        Class<?> loaderType = Class.forName("net.fabricmc.loader.api.FabricLoader", true, game);
        Object loader = loaderType.getMethod("getInstance").invoke(null);
        if ((boolean) loaderType.getMethod("isModLoaded", String.class).invoke(loader, "grinch_native"))
            throw new Problem("Grinch ist in diesem Profil schon als Mod installiert. Menütaste: Rechte Shift.");
        String version = minecraftVersion(loaderType, loader);
        if (!"1.21.11".equals(version)) throw new Problem("Grinch braucht Minecraft 1.21.11, hier läuft " + version + ".");
        if (System.getProperty("grinch.injected") != null) throw new Problem("Grinch läuft in diesem Minecraft schon. Eine neuere Version lädst du nach einem Neustart von Minecraft.");

        Path jar = Path.of(InjectAgent.class.getProtectionDomain().getCodeSource().getLocation().toURI());
        launcherType.getMethod("addToClassPath", Path.class, String[].class).invoke(launcher, jar, new String[0]);
        Class<?> client = Class.forName("grinch.fabric.GrinchClient", true, game);
        if (client.getClassLoader() != game) throw new Problem("Fabric hat Grinch nicht in das Spiel geladen.");
        System.setProperty("grinch.injected", "true");

        List<String> missing = new GamePatcher(game).install(inst);
        if (missing.contains("flipFrame")) throw new Problem("Der Bildaufbau des Spiels ließ sich nicht einbinden.");
        if (!(boolean) client.getMethod("startInjected").invoke(null))
            throw new Problem("Die native Bibliothek ließ sich nicht laden. Näheres steht im Spiel-Log.");
        return missing.isEmpty() ? "alle Funktionen eingebunden" : "ohne: " + String.join(", ", missing);
    }

    /** Fabric Loader sits in the application class loader, or in one a launcher put above the game. */
    private static Class<?> fabricLauncher() throws Problem {
        List<ClassLoader> loaders = new ArrayList<>();
        loaders.add(ClassLoader.getSystemClassLoader());
        for (Thread t : Thread.getAllStackTraces().keySet())
            for (ClassLoader l = t.getContextClassLoader(); l != null; l = l.getParent())
                if (!loaders.contains(l)) loaders.add(l);
        Class<?> found = null;
        for (ClassLoader l : loaders) {
            try {
                Class<?> c = Class.forName("net.fabricmc.loader.impl.launch.FabricLauncherBase", true, l);
                if (c.getMethod("getLauncher").invoke(null) != null) return c;
                found = c;
            } catch (ReflectiveOperationException | LinkageError ignored) {
                // not this one
            }
        }
        if (found != null) return found;
        throw new Problem("In diesem Minecraft läuft kein Fabric. Bitte ein Fabric-Profil 1.21.11 starten.");
    }

    private static String minecraftVersion(Class<?> loaderType, Object loader) throws ReflectiveOperationException {
        Object mod = ((java.util.Optional<?>) loaderType.getMethod("getModContainer", String.class).invoke(loader, "minecraft")).orElseThrow();
        ClassLoader l = loaderType.getClassLoader();
        Object meta = Class.forName("net.fabricmc.loader.api.ModContainer", true, l).getMethod("getMetadata").invoke(mod);
        Object version = Class.forName("net.fabricmc.loader.api.metadata.ModMetadata", true, l).getMethod("getVersion").invoke(meta);
        return (String) Class.forName("net.fabricmc.loader.api.Version", true, l).getMethod("getFriendlyString").invoke(version);
    }
}
