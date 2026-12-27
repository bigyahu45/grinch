package grinch.fabric;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URI;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.HexFormat;
import java.util.List;
import java.util.Properties;
import java.util.Queue;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.jar.JarFile;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import net.fabricmc.loader.api.FabricLoader;

final class Updater {
    static final String REPOSITORY = "https://api.github.com/repos/bigyahu45/grinch/contents/jars/";
    private static final String MANIFEST = "latest.properties";
    private static final Pattern JAR_NAME = Pattern.compile("grinch-[0-9]+(\\.[0-9]+)*-(release|debug)\\.jar");
    private static final Pattern VERSION = Pattern.compile("[0-9]{1,6}(\\.[0-9]{1,6}){0,3}");
    private static final int MAX_MANIFEST = 64 * 1024;
    private static final int MAX_JAR = 32 * 1024 * 1024;

    private static final AtomicBoolean STARTED = new AtomicBoolean();
    private static final Queue<String> LOG = new ConcurrentLinkedQueue<>();
    private static final Queue<String> TOASTS = new ConcurrentLinkedQueue<>();
    private static Staged pending;
    private static boolean mayApply;

    record Staged(Path file, Path current, Path target, String version) {}

    static final class HttpStatus extends IOException {
        final int code;
        HttpStatus(int code) {
            super("HTTP " + code);
            this.code = code;
        }
    }

    private Updater() {}

    static void start() {
        if (!STARTED.compareAndSet(false, true)) return;
        Thread thread = new Thread(Updater::run, "Grinch updater");
        thread.setDaemon(true);
        thread.start();
    }

    static String pollLog() { return LOG.poll(); }
    static String pollToast() { return TOASTS.poll(); }

    private static void run() {
        try {
            FabricLoader loader = FabricLoader.getInstance();
            Path config = loader.getConfigDir().resolve("grinch");
            if (!enabled(config.resolve("updater.properties"))) {
                LOG.add("updater: disabled in config/grinch/updater.properties");
                return;
            }
            Path jar = ownJar(loader);
            if (jar == null) {
                LOG.add("updater: Grinch does not run from a plain JAR file, skipping");
                return;
            }
            Staged staged = stage(REPOSITORY, token(), jar, BuildInfo.VERSION, BuildInfo.VARIANT, BuildInfo.MINECRAFT);
            if (staged == null) {
                LOG.add("updater: " + BuildInfo.VERSION + " is up to date");
                return;
            }
            LOG.add("updater: " + staged.version() + " downloaded and verified");
            Runtime.getRuntime().addShutdownHook(new Thread(() -> apply(true), "Grinch update"));
            synchronized (Updater.class) { pending = staged; }
            apply(false);
        } catch (HttpStatus e) {
            LOG.add("updater: " + e.getMessage() + (e.code == 401 || e.code == 403 || e.code == 404
                ? " - repository is private or the token in ~/.config/grinch/github-token is missing/invalid" : ""));
        } catch (IOException | LinkageError | RuntimeException e) {
            LOG.add("updater: failed: " + e);
        }
    }

    static void gameStarted() {
        synchronized (Updater.class) { mayApply = true; }
        apply(false);
    }

    private static synchronized void apply(boolean exiting) {
        if (pending == null || !(mayApply || exiting)) return;
        Staged staged = pending;
        pending = null;
        try {
            install(staged);
            LOG.add("updater: installed " + staged.target().getFileName() + ", active after a restart");
            TOASTS.add("Grinch " + staged.version() + " installiert - Minecraft neu starten");
        } catch (IOException e) {
            LOG.add("updater: could not replace the JAR: " + e);
        }
    }

    private static boolean enabled(Path file) throws IOException {
        if (!Files.exists(file)) {
            Files.createDirectories(file.getParent());
            Files.writeString(file, "autoUpdate=true\n");
            return true;
        }
        Properties p = new Properties();
        try (InputStream in = Files.newInputStream(file)) { p.load(in); }
        return Boolean.parseBoolean(p.getProperty("autoUpdate", "true").trim());
    }

    private static String token() throws IOException {
        String xdg = System.getenv("XDG_CONFIG_HOME");
        Path root = xdg != null && !xdg.isBlank() ? Path.of(xdg) : Path.of(System.getProperty("user.home"), ".config");
        Path file = root.resolve("grinch").resolve("github-token");
        return Files.isRegularFile(file) ? Files.readString(file).trim() : "";
    }

    private static Path ownJar(FabricLoader loader) {
        List<Path> paths = loader.getModContainer("grinch_native").orElseThrow().getOrigin().getPaths();
        if (paths.size() != 1) return null;
        Path jar = paths.get(0).toAbsolutePath();
        return Files.isRegularFile(jar, LinkOption.NOFOLLOW_LINKS) && jar.toString().endsWith(".jar") ? jar : null;
    }

    static Staged stage(String repository, String token, Path jar, String version, String variant, String minecraft)
            throws IOException {
        removeLeftovers(jar.getParent());
        Properties manifest = new Properties();
        manifest.load(new ByteArrayInputStream(fetch(repository + MANIFEST, token, MAX_MANIFEST)));
        String latest = manifest.getProperty("version", "");
        if (compare(latest, version) <= 0) return null;
        if (!minecraft.equals(manifest.getProperty("minecraft"))) {
            throw new IOException(latest + " is for Minecraft " + manifest.getProperty("minecraft"));
        }
        String name = manifest.getProperty(variant + ".file", "");
        String hash = manifest.getProperty(variant + ".sha256", "");
        if (!JAR_NAME.matcher(name).matches()) throw new IOException("invalid file name in update manifest");

        byte[] bytes = fetch(repository + name, token, MAX_JAR);
        if (!sha256(bytes).equalsIgnoreCase(hash)) throw new IOException("checksum mismatch for " + name);
        Path file = Files.createTempFile(jar.getParent(), ".grinch-update-", ".tmp");
        boolean valid = false;
        try {
            Files.write(file, bytes);
            Properties build = new Properties();
            try (JarFile archive = new JarFile(file.toFile())) {
                ZipEntry entry = archive.getEntry(BuildInfo.RESOURCE);
                if (entry == null || archive.getEntry("fabric.mod.json") == null) throw new IOException(name + " is not a Grinch JAR");
                try (InputStream in = archive.getInputStream(entry)) { build.load(in); }
            }
            if (!latest.equals(build.getProperty("version")) || !variant.equals(build.getProperty("variant"))) {
                throw new IOException(name + " does not contain " + latest + " " + variant);
            }
            file.toFile().deleteOnExit();
            valid = true;
        } finally {
            if (!valid) Files.deleteIfExists(file);
        }
        Path target = JAR_NAME.matcher(jar.getFileName().toString()).matches() ? jar.resolveSibling(name) : jar;
        return new Staged(file, jar, target, latest);
    }

    private static void removeLeftovers(Path directory) throws IOException {
        long limit = System.currentTimeMillis() - 3_600_000L;
        try (DirectoryStream<Path> files = Files.newDirectoryStream(directory, ".grinch-update-*.tmp")) {
            for (Path file : files) {
                if (Files.getLastModifiedTime(file).toMillis() < limit) Files.deleteIfExists(file);
            }
        }
    }

    static void install(Staged staged) throws IOException {
        if (System.getProperty("os.name", "").startsWith("Windows")) {
            installAfterExit(staged);
            return;
        }
        Files.setPosixFilePermissions(staged.file(), Files.getPosixFilePermissions(staged.current()));
        Files.move(staged.file(), staged.current(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        if (!staged.target().equals(staged.current())) {
            Files.move(staged.current(), staged.target(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        }
    }

    // Windows keeps a loaded JAR locked: a small Java process waits for the game to end and swaps it then.
    private static void installAfterExit(Staged staged) throws IOException {
        Path copy = Files.createTempFile(staged.file().getParent(), ".grinch-update-", ".tmp"); // the staged file goes when the game does
        Files.copy(staged.file(), copy, StandardCopyOption.REPLACE_EXISTING);
        // run from a copy of this version: it surely has the helper, and the installed JAR stays free
        Path tool = Files.createTempFile(staged.file().getParent(), ".grinch-update-", ".tmp");
        Files.copy(staged.current(), tool, StandardCopyOption.REPLACE_EXISTING);
        new ProcessBuilder(Path.of(System.getProperty("java.home"), "bin", "javaw.exe").toString(), "-cp", tool.toString(),
            UpdateHelper.class.getName(), Long.toString(ProcessHandle.current().pid()),
            copy.toString(), staged.current().toString(), staged.target().toString())
            .redirectErrorStream(true).redirectOutput(ProcessBuilder.Redirect.DISCARD).start();
    }

    static int compare(String a, String b) throws IOException {
        if (!VERSION.matcher(a).matches() || !VERSION.matcher(b).matches()) {
            throw new IOException("invalid version: '" + a + "' / '" + b + "'");
        }
        String[] x = a.split("\\."), y = b.split("\\.");
        for (int i = 0; i < Math.max(x.length, y.length); i++) {
            int c = Integer.compare(i < x.length ? Integer.parseInt(x[i]) : 0, i < y.length ? Integer.parseInt(y[i]) : 0);
            if (c != 0) return c;
        }
        return 0;
    }

    private static byte[] fetch(String url, String token, int limit) throws IOException {
        HttpURLConnection c = (HttpURLConnection) URI.create(url).toURL().openConnection();
        c.setInstanceFollowRedirects(false);
        c.setConnectTimeout(10_000);
        c.setReadTimeout(30_000);
        c.setUseCaches(false);
        c.setRequestProperty("Accept", "application/vnd.github.raw+json");
        c.setRequestProperty("User-Agent", "grinch-updater/" + BuildInfo.VERSION);
        if (!token.isEmpty()) c.setRequestProperty("Authorization", "Bearer " + token);
        try {
            int code = c.getResponseCode();
            if (code != 200) throw new HttpStatus(code);
            try (InputStream in = c.getInputStream()) {
                byte[] bytes = in.readNBytes(limit + 1);
                if (bytes.length > limit) throw new IOException("download is too large");
                return bytes;
            }
        } finally {
            c.disconnect();
        }
    }

    private static String sha256(byte[] bytes) {
        try {
            return HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(bytes));
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }
}
