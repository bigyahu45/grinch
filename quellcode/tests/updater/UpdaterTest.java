package grinch.fabric;

import com.sun.net.httpserver.HttpServer;
import java.io.IOException;
import java.net.InetSocketAddress;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.HashMap;
import java.util.HexFormat;
import java.util.List;
import java.util.Map;
import java.util.stream.Stream;

public final class UpdaterTest {
    private static final Map<String, byte[]> FILES = new HashMap<>();
    private static String base;
    private static Path mods;

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static List<String> names() throws IOException {
        try (Stream<Path> s = Files.list(mods)) { return s.map(p -> p.getFileName().toString()).sorted().toList(); }
    }

    private static void manifest(String version, String mc, String file, String sha) {
        FILES.put("latest.properties", ("version=" + version + "\nminecraft=" + mc + "\n" + BuildInfo.VARIANT + ".file=" + file
            + "\n" + BuildInfo.VARIANT + ".sha256=" + sha + "\n").getBytes(StandardCharsets.UTF_8));
    }

    private static void rejected(Path jar, String token, String what) throws IOException {
        List<String> before = names();
        byte[] content = Files.readAllBytes(jar);
        try {
            Updater.stage(base, token, jar, "0.1", BuildInfo.VARIANT, BuildInfo.MINECRAFT);
        } catch (IOException expected) {
            check(names().equals(before) && java.util.Arrays.equals(content, Files.readAllBytes(jar)), what + ": files changed");
            return;
        }
        throw new AssertionError(what + ": accepted");
    }

    public static void main(String[] args) throws Exception {
        HttpServer server = HttpServer.create(new InetSocketAddress("127.0.0.1", 0), 0);
        server.createContext("/", x -> {
            byte[] body = FILES.get(x.getRequestURI().getPath().substring(1));
            boolean allowed = "Bearer secret".equals(x.getRequestHeaders().getFirst("Authorization"));
            if (body == null || !allowed) x.sendResponseHeaders(404, -1);
            else { x.sendResponseHeaders(200, body.length); x.getResponseBody().write(body); }
            x.close();
        });
        server.start();
        base = "http://127.0.0.1:" + server.getAddress().getPort() + "/";
        mods = Files.createTempDirectory("grinch-mods");
        try {
            String v = BuildInfo.VERSION, variant = BuildInfo.VARIANT, mc = BuildInfo.MINECRAFT;
            byte[] real = Files.readAllBytes(Path.of(System.getenv("GRINCH_JAR")));
            String sha = HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(real));
            String name = "grinch-" + v + "-" + variant + ".jar";
            FILES.put(name, real);
            Path old = Files.writeString(mods.resolve("grinch-0.1-" + variant + ".jar"), "old");

            check(Updater.compare("0.10", "0.9") > 0 && Updater.compare("1.0", "1") == 0 && Updater.compare("0.9", "0.10") < 0, "version order");
            manifest(v, mc, name, sha);
            check(Updater.stage(base, "secret", old, v, variant, mc) == null, "same version must not update");
            manifest("0.0.5", mc, name, sha);
            check(Updater.stage(base, "secret", old, "0.1", variant, mc) == null, "no downgrade");

            manifest(v, mc, name, sha);
            rejected(old, "", "missing token");
            manifest(v, mc, name, (sha.startsWith("00") ? "11" : "00") + sha.substring(2));
            rejected(old, "secret", "wrong checksum");
            manifest(v, mc, "../" + name, sha);
            rejected(old, "secret", "path traversal");
            manifest(v, "1.21.12", name, sha);
            rejected(old, "secret", "other Minecraft version");
            manifest("99.0", mc, name, sha);
            rejected(old, "secret", "version mismatch inside the JAR");

            manifest(v, mc, name, sha);
            Updater.Staged staged = Updater.stage(base, "secret", old, "0.1", variant, mc);
            check(staged != null && Files.readString(old).equals("old"), "staging must not touch the running JAR");
            Updater.install(staged);
            check(names().equals(List.of(name)), "exactly the new JAR remains, got " + names());
            check(java.util.Arrays.equals(real, Files.readAllBytes(mods.resolve(name))), "content");

            Path custom = Files.writeString(mods.resolve("mein-mod.jar"), "old");
            Updater.install(Updater.stage(base, "secret", custom, "0.1", variant, mc));
            check(java.util.Arrays.equals(real, Files.readAllBytes(custom)), "custom file name is kept");

            // Windows: the swap after the game has ended, with a new name and with a custom one
            Path update = Files.writeString(mods.resolve("update.tmp"), "new");
            UpdateHelper.replace(update, custom, mods.resolve("grinch-9.jar"));
            check(!Files.exists(custom) && Files.readString(mods.resolve("grinch-9.jar")).equals("new"), "helper renames");
            Files.writeString(update, "newer");
            UpdateHelper.replace(update, mods.resolve("grinch-9.jar"), mods.resolve("grinch-9.jar"));
            check(Files.readString(mods.resolve("grinch-9.jar")).equals("newer"), "helper keeps the name");
            System.out.println("Auto-update checks passed");
        } finally {
            server.stop(0);
            try (Stream<Path> s = Files.list(mods)) { for (Path p : s.toList()) Files.delete(p); }
            Files.delete(mods);
        }
    }
}
