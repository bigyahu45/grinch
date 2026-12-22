Compile-time stubs only. They are NEVER packaged into the mod JAR.
They mirror the tiny part of the Fabric Loader / Sponge Mixin API that Grinch uses, so the Java
sources can be compiled when no Minecraft launcher library directory is available.
Retention must match real Sponge Mixin: @Mixin = CLASS, @Inject = RUNTIME.
With CLASS retention on @Inject, Mixin silently ignores every injector.
