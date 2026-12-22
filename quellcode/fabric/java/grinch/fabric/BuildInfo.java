package grinch.fabric;

import java.io.IOException;
import java.io.InputStream;
import java.util.Properties;

final class BuildInfo {
    static final String RESOURCE = "grinch-build.properties";
    static final String VERSION;
    static final String VARIANT;
    static final String MINECRAFT;

    static {
        Properties p = new Properties();
        try (InputStream in = BuildInfo.class.getResourceAsStream("/" + RESOURCE)) {
            if (in != null) p.load(in);
        } catch (IOException e) {
            p.clear();
        }
        VERSION = p.getProperty("version", "0");
        VARIANT = p.getProperty("variant", "release");
        MINECRAFT = p.getProperty("minecraft", "");
    }

    private BuildInfo() {}
}
