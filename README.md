# grinch
a minecraft client

![Menü](bilder/menu.png)

- `quellcode/` – kompletter Quellcode (Linux-Port für Omarchy/Arch, Fabric 1.21.11), Bauanleitung in `quellcode/README-LINUX.md`
- `jars/` – fertige JARs, Name = `grinch-<version>-<typ>.jar`
  - `grinch-0.17-release.jar` – normal benutzen
  - `grinch-0.17-debug.jar` – mit Debug-Symbolen
  - alle anderen – ältere Versionen

**Neueste Version: 0.17**

Diagnose: Die Mod schreibt `[Grinch 0.17] ...` in die `latest.log` und die Datei `~/.local/share/Grinch/debug.log`. Beides bei Problemen mitschicken.

0.2: OpenGL-Start über das GLFW des Spiels (statt libGL/GLX), Init-Timeout 180 s statt 15 s, Diagnose-Log immer aktiv.

Status: bis 0.13 nur per Unit-/Fake-GLFW-/JVM-Ladetest geprüft. Ab 0.14 zusätzlich im echten Minecraft 1.21.11 im Einzelspieler getestet (Software-Rendering, XWayland-Weg): Menü öffnen und schließen, Chat, Welt verlassen und neu betreten.

0.3: Statusmeldungen in `latest.log` (`[Grinch 0.3]`), Mod-Version korrigiert (0.3.0).
0.4: Render-Hook am Anfang von `flipFrame` (statt am glfwSwapBuffers-Aufruf) plus Ersatz-Hook über die Fabric-HUD-API, falls der Mixin nicht greift.
0.5: HUD-Ersatz-Hook repariert (Reflection auf Event), springt nach 60 Frames ein.
0.6: Mixin-Klassen umbenannt (hat das Menü-Problem nicht behoben).

0.7: Ursache behoben: `@Inject` war durch einen falschen Compile-Stub nicht zur Laufzeit sichtbar, deshalb ignorierte Mixin alle vier Hooks (0.1 bis 0.6). Neuer Test `mixin_annotations` prüft das.

0.8: Menü öffnet nur noch in einer Welt; außerhalb hängt sich Grinch nicht mehr in Maus und Tastatur ein. Endlosschleife mit anderen Mods behoben, durch die Klicks nicht beim Spiel ankamen.

0.9: Auto-Update.

0.10: Neues Menü: ein Fenster mit Kategorien, Modulliste und Einstellungen, eigene Schrift (Schibsted Grotesk, OFL), gedämpfte Farben. Esc schließt das Menü.

0.11: Menü und Modul-Hotkeys reagieren nicht mehr in Chat, Inventar und anderen Fenstern. Esc schließt das Menü immer beim ersten Drücken. Tasten bleiben beim Öffnen nicht mehr hängen.

0.12: Auto Drain erkennt eigenes Wasser und eigene Lava (Einstellung „Own Liquid“) und zielt nur noch auf Quellblöcke.

0.13: Die Akzentfarbe gilt für Menü, HUD und alle Module mit Theme-Farbe. Farbfelder von Player ESP, Item ESP und Trajectories angeschlossen.

0.14: Beim ersten Betreten einer Welt zeigt Grinch einmal an, welche Taste das Menü öffnet. Das Log nennt die Menütaste und sagt, wenn sie wegen eines offenen Fensters (z. B. Chat) ignoriert wurde. Einstellungen werden erst vollständig geschrieben und dann ausgetauscht; ein beschädigtes Profil bleibt als `<name>.cfg.broken` erhalten. `release.sh` ändert `jars/` nur noch, wenn Build und Tests durchlaufen.

0.15: Das HUD zeigt die echte Version statt immer „1.0“. Die Modulliste endet am Bildschirmrand mit „+N more“.

0.16: Die Sperre für Welt-Module gilt jetzt im Client-Kern und nicht nur im Menü. Damit läuft auch der Test `activity_ui_config` durch.

0.17: Das Modul „Chat“ blockiert den Chat nicht mehr (es hatte die Minecraft-Option „Chat: Ausgeblendet“ gesetzt, die auch nach einem Absturz blieb). Eigene Chatzeilen erscheinen wieder, in richtiger Reihenfolge, und blenden aus. Die Zusatztaste öffnet den Chat.

## Auto-Update
- Grinch prüft bei jedem Spielstart `jars/latest.properties` in diesem Repo, lädt eine neuere JAR, prüft SHA-256, Version und Minecraft-Version und ersetzt sich im Mods-Ordner. Aktiv wird sie nach einem Neustart.
- Abschalten: `autoUpdate=false` in `config/grinch/updater.properties` der Instanz.
- Privates Repo: Lese-Token (Fine-grained, nur dieses Repo, nur `Contents: Read-only`) in `~/.config/grinch/github-token` ablegen. Den Token nie ins Repo legen. Ist das Repo öffentlich, ist kein Token nötig.
- Wer in dieses Repo pushen darf, kann Code auf allen Rechnern ausführen, die Auto-Update nutzen.

## Neue Version veröffentlichen
1. `GRINCH_VERSION` in `quellcode/CMakeLists.txt` erhöhen.
2. `quellcode/release.sh` ausführen.
3. Committen und auf `main` pushen.
