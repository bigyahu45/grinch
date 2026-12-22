# grinch
a minecraft client

- `quellcode/` – kompletter Quellcode (Linux-Port für Omarchy/Arch, Fabric 1.21.11), Bauanleitung in `quellcode/README-LINUX.md`
- `jars/` – fertige JARs, Name = `grinch-<version>-<typ>.jar`
  - `grinch-0.2-release.jar` – normal benutzen
  - `grinch-0.2-debug.jar` – mit Debug-Symbolen
  - `grinch-0.1-*.jar` – ältere Version

**Neueste Version: 0.2**

Log (immer an): `~/.local/share/Grinch/debug.log` – bei Problemen bitte mitschicken.

0.2: OpenGL-Start über das GLFW des Spiels (statt libGL/GLX), Init-Timeout 180 s statt 15 s, Diagnose-Log immer aktiv.

Status: gebaut und per Unit-/Fake-GLFW-/JVM-Ladetest geprüft, nicht im echten Minecraft getestet.
