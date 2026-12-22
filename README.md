# grinch
a minecraft client

- `quellcode/` – kompletter Quellcode (Linux-Port für Omarchy/Arch, Fabric 1.21.11), Bauanleitung in `quellcode/README-LINUX.md`
- `jars/` – fertige JARs, Name = `grinch-<version>-<typ>.jar`
  - `grinch-0.6-release.jar` – normal benutzen
  - `grinch-0.6-debug.jar` – mit Debug-Symbolen
  - `grinch-0.5-*.jar` – ältere Version

**Neueste Version: 0.6**

Diagnose: Die Mod schreibt `[Grinch 0.6] ...` in die `latest.log` und die Datei `~/.local/share/Grinch/debug.log`. Beides bei Problemen mitschicken.

0.2: OpenGL-Start über das GLFW des Spiels (statt libGL/GLX), Init-Timeout 180 s statt 15 s, Diagnose-Log immer aktiv.

Status: gebaut und per Unit-/Fake-GLFW-/JVM-Ladetest geprüft, nicht im echten Minecraft getestet.

0.3: Statusmeldungen in `latest.log` (`[Grinch 0.3]`), Mod-Version korrigiert (0.3.0).
0.4: Render-Hook am Anfang von `flipFrame` (statt am glfwSwapBuffers-Aufruf) plus Ersatz-Hook über die Fabric-HUD-API, falls der Mixin nicht greift.
0.5: HUD-Ersatz-Hook repariert (Reflection auf Event), springt nach 60 Frames ein.
0.6: Mixin-Klassen eindeutig umbenannt (Grinch*Hook), damit Mixin-Canceller sie nicht blockieren; Render-Hook sollte am Frame-Ende laufen.
