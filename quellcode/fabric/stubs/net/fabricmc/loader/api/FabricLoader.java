package net.fabricmc.loader.api;

import java.nio.file.Path;
import java.util.Optional;

public interface FabricLoader {
    static FabricLoader getInstance() { throw new UnsupportedOperationException("compile-time stub"); }
    Path getConfigDir();
    Optional<ModContainer> getModContainer(String id);
}
