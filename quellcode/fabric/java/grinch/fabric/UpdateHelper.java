package grinch.fabric;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;

/** Windows only, started by Updater: game process id, new JAR, installed JAR, new name for it. */
public final class UpdateHelper {
    private UpdateHelper() {}

    public static void main(String[] args) throws Exception {
        ProcessHandle game = ProcessHandle.of(Long.parseLong(args[0])).orElse(null);
        if (game != null) game.onExit().join();
        replace(Path.of(args[1]), Path.of(args[2]), Path.of(args[3]));
        Files.deleteIfExists(Path.of(args[1])); // our own JAR is locked: Updater removes it at a later start
    }

    static void replace(Path update, Path current, Path target) throws IOException, InterruptedException {
        Path staged = target.resolveSibling(target.getFileName() + ".tmp");
        Files.copy(update, staged, StandardCopyOption.REPLACE_EXISTING);
        for (int tries = 0; ; tries++) { // a virus scanner may hold the file for a moment
            try {
                Files.move(staged, target, StandardCopyOption.REPLACE_EXISTING);
                if (!target.equals(current)) Files.deleteIfExists(current);
                return;
            } catch (IOException e) {
                if (tries == 20) {
                    Files.deleteIfExists(staged);
                    if (!target.equals(current) && Files.exists(current)) Files.deleteIfExists(target); // never two versions
                    throw e;
                }
                Thread.sleep(500);
            }
        }
    }
}
