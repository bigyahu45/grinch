Compile-time stubs only. They are NEVER packaged into the mod JAR.
They mirror the tiny part of the Fabric Loader / Sponge Mixin API that Grinch uses, so the Java
sources can be compiled when no Minecraft launcher library directory is available.
The CLASS retention on @Mixin/@Inject matches the real Sponge Mixin annotations.
