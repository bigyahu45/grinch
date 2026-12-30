# grinch
a minecraft client

![Menü](bilder/menu.png)

![Menü in Weiß](bilder/menu-hell.png)

- `quellcode/` – kompletter Quellcode (Linux und Windows, Fabric 1.21.11), Bauanleitung in `quellcode/README-LINUX.md`
- `jars/` – fertige JARs, Name = `grinch-<version>-<typ>.jar`
  - `grinch-0.33-release.jar` – die Mod für Linux und Windows, kommt in den Ordner `mods`
  - `grinch-0.33-debug.jar` – mit Debug-Symbolen
  - alle anderen – ältere Versionen
- `injectebles/` – Grinch in ein laufendes Minecraft laden
  - `Grinch.exe` – Windows: lädt die neueste Version in ein laufendes Minecraft und hält sich selbst aktuell
  - `grinch-inject-linux` – Linux: dasselbe ohne Wine, über die Attach-Schnittstelle von Java

**Neueste Version: 0.33**

Diagnose: Die Mod schreibt `[Grinch 0.33] ...` in die `latest.log` und die Datei `~/.local/share/Grinch/debug.log` (Windows: `%LOCALAPPDATA%\Grinch\debug.log`). Beides bei Problemen mitschicken.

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

0.18: Module, die eingeschaltet nichts oder das Falsche taten, repariert. Alle 141 Module liefen dafür einzeln im Einzelspieler mit einem zweiten Spieler (Carpet).
- Anker, Kristalle, Karren: Blockabfragen erkennen Anker, Obsidian usw. wieder. Auto Obby Crystal, Auto Anchor, Safe Anchor, Double Anchor, Anchor/Cart Pearl Catch, Auto Cart, Cart Refill und Cart Stealer arbeiten.
- Bewegung: Strafe, Auto Loot und Freelook (Ersatzmodus) hatten links und rechts vertauscht. Freelook dreht nur noch die Kamera.
- Inventar: Auto Elytra legt die Elytra an und startet. Auto Soup isst und wirft nur leere Schüsseln weg. Auto Tool und Fast Break nehmen den Block im Fadenkreuz.
- Anzeige: Render Optimizer (Hurt Cam, Feuer, Partikel, GUI-Hintergrund, Scoreboard, Titel, Hotbar-Text, Ladebildschirm), No Bounce, Anti Resource Pack, Streamer Mode, Name Hider und Item ESP sind angeschlossen.
- Misplace verschob in die falsche Richtung.
- Neue Standardwerte, weil die alten das Modul wirkungslos machten: Target Indicator, Auto Item (Tool, Sword), Friends (Mittelklick), Render Optimizer (Hurt Cam, Feuer), Refill, Timer 1.2, Fast Break 1.3, Freelook auf Alt links, Teams auf „Color“. Gespeicherte Profile werden einmal angepasst. Fehlt einem Modul eine Taste, sagt es das beim Einschalten.
- Nicht im Spiel geprüft: Anti Resource Pack (braucht einen Server mit Paket). Rund 180 Untereinstellungen haben noch keine Wirkung.

0.19: Windows.
- Die Mod-JAR läuft jetzt unter Linux und Windows (x86_64). Vorher enthielt sie nur die Linux-Bibliothek, deshalb kam unter Windows kein Menü.
- `grinch-0.19-windows.exe` lädt Grinch in ein laufendes Minecraft 1.21.11 mit Fabric. Sie nutzt die Attach-Schnittstelle von Java, versteckt nichts und braucht keine Installation. Nach einem Neustart des Spiels ist Grinch wieder weg.
- Der unscharfe Menühintergrund war schwarz, weil Minecraft 1.21.11 eigene Sampler gebunden lässt.
- Auto-Update unter Windows: Die JAR ist gesperrt, solange das Spiel läuft, und wird deshalb nach dem Beenden getauscht.
- Getestet mit Windows-Java unter Wine, nicht auf einem echten Windows.

0.20: Grinch.exe hat ein richtiges Fenster statt eines Textfensters.
- Zeigt alle laufenden Minecraft-Fenster, lädt Grinch per Knopf und meldet, ob es geklappt hat.
- Die EXE liegt jetzt im Ordner `injectebles/`.
- Falsche Zeichen statt Umlauten sind damit weg. Die Option `--no-pause` gibt es nicht mehr.
- An der Mod selbst hat sich nichts geändert.
- Getestet unter Wine, nicht auf einem echten Windows.

0.21: Neues Aussehen, Farben zum Einstellen.
- Menü neu gestaltet: Reiter oben, zwei Spalten mit Kästchen, Regler als gefüllte Balken, harte Kanten. HUD-Karten, Meldungen und Grinch.exe passen dazu.
- Unter Settings → Appearance gibt es zwei Balken: einen für die Farbe (nur Pastelltöne) und einen von Schwarz bis Weiß. Die Schrift passt sich an und bleibt auf jeder Stufe lesbar.
- Alles, was Grinch zeichnet, ist pastellig, auch ESP-Farben und alte Profile. Gespeicherte Farben werden dabei nicht überschrieben. Der Farbwähler der Module hat ebenfalls Balken: Farbe, Schwarz bis Weiß, Deckkraft.
- Grinch.exe übernimmt die Farben aus dem Menü.

0.22: Ladeanimation, Ambience und Auto Mace überarbeitet.

- Grinch.exe zeigt beim Laden eine Animation. Der Balken läuft durch, bis Java geantwortet hat, und füllt sich erst, wenn Grinch wirklich geladen ist. Sind Animationen in Windows abgeschaltet, steht er still.
- Ambience ist neu: Nebel, Himmel und Tageszeit werden im Spiel selbst geändert statt als Farbflächen über das Bild gelegt. Start, Custom Time und Time wirken jetzt. Himmel und Wolken laufen in den Nebel aus, alles blendet weich ein und aus. Wasser, Lava und die echte Zeit der Welt bleiben unberührt.
- Auto Mace nimmt den Streitkolben erst kurz vor dem Treffer in die Hand und misst die Reichweite bis zur Hitbox statt bis zu den Füßen. „Best Mace“ (früher Breach Check) rechnet aus, ob Breach oder Density mehr Schaden macht. Stun Slam schlägt nur noch auf erhobene Schilde. Die Elytra wird nur einmal abgelegt, und abgebrochene Stürze geben den Slot zurück.
- Neue Standardwerte bei Auto Mace: ab 3 Blöcken Fall (vorher 10), Best Mace und Swap Back an. Unveränderte Profile werden einmal umgestellt, eigene Werte bleiben.

![Ambience](bilder/ambience.png)

0.23: Menü, eigene Makros und eine EXE, die sich selbst aktualisiert.

- Menü wieder in der Anordnung von 0.20: Kategorien links, Module als eine Liste in der Mitte, Einstellungen rechts. Es sieht jetzt aus wie die Fenster von Minecraft: erhabene Tasten, eingelassene Felder. Die Farbbalken bleiben.
- Eigene Makros unter Macros: Starttaste, Schritte (Taste drücken, halten, loslassen, Mausklick, warten), Verzögerung als Spanne von–bis, Wiederholen beim Halten. Sie werden im Profil gespeichert.
- Bedingungen für Makros: läuft nur, wenn bestimmte Items in bestimmten Hotbar-Slots liegen.
- Makros schicken dem Spiel echte Tastenereignisse, deshalb wirkt jede Taste aus der Steuerung, auch die von anderen Mods. In Kisten, Inventar, Chat und im Grinch-Menü sind sie aus, und gehaltene Tasten werden losgelassen.
- Die bisherigen festen Makros heißen jetzt „Quick items“.
- Es gibt nur noch eine `Grinch.exe`. Sie holt beim Start und vor jedem Laden die neueste Version, prüft SHA-256, ersetzt sich selbst und macht weiter. Ohne Internet nimmt sie die Version, die sie enthält.

![Makros](bilder/makros.png)

0.24: Schlankeres Aussehen und die Mod-Datei per Knopf.

- Menü und `Grinch.exe` sind flach und fein: Haarlinien statt 3D-Kanten, schmale Regler, kleine Kästchen mit Haken. Farbe gibt es nur dort, wo etwas an ist. Anordnung und Farbbalken bleiben.
- `Grinch.exe` hat einen zweiten Knopf: „Neueste Mod-Datei (.jar) herunterladen“. Er holt die neueste Mod, prüft SHA-256, legt sie in den Ordner Downloads und zeigt sie im Explorer.

0.25: Großer Test aller Module, rund 100 Fehler behoben.

- Alle 141 Module einzeln im Einzelspieler geprüft und rund 100 Fehler behoben. 78 Einstellungen, die nichts taten, wirken jetzt.
- Leere Hand: Grinch hielt das zuletzt benutzte Item für gehalten, „Weapon Only“ schlug deshalb mit der Faust zu.
- Kisten, die Grinch schließt, schließt jetzt auch der Server. Vorher ignorierte er danach Klicks im Inventar.
- Combat: Anchor Exploder sprengt nicht, wenn es dich töten würde. Aim Assist zielt nicht durch Wände. Instant Crossbow, Breach Swap, Cart Aura, Cart Pearl Catch, Mace Pot, Auto Elytra und viele andere tun, was sie beschreiben.
- Visual: Radar war gespiegelt, Trajectories zeigte eine falsche Bahn, Name Tags saßen daneben. Full Bright, XRay und Render Optimizer stören sich nicht mehr und lassen deine Helligkeit in Ruhe.
- Movement und Utility: Timer, Fast Break, Block-in, Auto Totem, Auto Armor, Auto Item, Chest Stealer und andere repariert. Options überschreibt deine Grafikeinstellungen nicht mehr.
- Menü: Profile mit Sonderzeichen lassen sich laden, beim Wechsel geht nichts verloren. Regler mit kleinem Bereich haben Nachkommastellen. Nach dem Schließen läuft die Figur nicht mehr weiter.
- `Grinch.exe` öffnet sich nach einem Update auch dann sichtbar, wenn sie minimiert war.
- Anders als vorher: Reach greift seltener, weil „Chance“ (ab Werk 60) jetzt zählt. No Miss Delay schluckt Klicks ins Leere, statt das Angriffstempo zu erhöhen. Player ESP zeigt ab Werk auch Items und Kristalle.

0.26: Eigene Farbe für den Client, eigene Pause für jeden Makro-Schritt.
- Settings → Appearance: zuerst „Client color“ mit zwei Balken (Farbe und Schwarz bis Weiß) für Menü, HUD-Karten und `Grinch.exe`, darunter „Accent color“ für alles, was an ist. Ganz links ist die Client-Farbe grau wie bisher.
- Die Schrift bleibt auf jeder Farbe und Helligkeit lesbar.
- Makros: Unter jedem Schritt steht seine Pause als Spanne. Sie folgt „Delay between steps“, bis du sie ziehst. Das Kreuz daneben stellt sie zurück. Alte Makros laufen unverändert.

![Farben](bilder/farben.png)

0.27: Seitentasten der Maus.
- Makros: Die Seitentasten (Mouse 4 bis Mouse 8) lassen sich als Starttaste und als Schritt eintragen, genau wie eine Taste: Feld anklicken, Seitentaste drücken.
- Dasselbe gilt für die Tasten der Module und die Menütaste.

0.28: Insta Cart: ein Tastendruck, ein Wagen.
- Neues Combat-Modul „Insta Cart“ mit „Trigger Key“ (Taste oder Seitentaste der Maus): legt dort, wo du hinschaust, Schiene und TNT-Wagen und sprengt ihn mit einem brennenden Pfeil. Danach geht es zurück auf deinen Slot.
- In die Hotbar gehören Schiene, TNT-Wagen und Bogen oder geladene Armbrust. Hat die Waffe kein Flame (Flamme), muss auch ein Feuerzeug hinein, denn nur ein brennender Pfeil zündet den Wagen.
- „Arrow first“ (ab Werk): Schiene und Wagen erscheinen erst, wenn der Pfeil schon fliegt. „Safe“ verhindert Explosionen, die dich töten könnten.
- Fehlt etwas, sagt Grinch was.
- Auto Cart: „Trigger Bind“ schießt jetzt auch wirklich. Vorher legte es nur Schiene und Wagen hin. „Switch Delay“ und „Min Charge“ gelten dafür.

0.29: Finder: zwölf Module, um Basen zu finden. Alle zum Ausprobieren, danach bleibt, was sich bewährt.
- Neue Kategorie „Finder“ im Menü. Prime Chunk Finder und Player Bypass sind dorthin umgezogen.
- Base Chance: merkt sich, wo andere Spieler wie lange und wie oft sind, und zeigt daraus eine Chance in Prozent. Bleibt je Server und Dimension gespeichert.
- Base Finder, Stash Finder, New Chunks, Tunnel Finder, Cave Traces, Portal Finder, Spawner Finder, Growth Finder, Hidden Light und Entity Traces suchen Spuren in den geladenen Chunks.
- Find List zeigt die nächsten Funde aller Finder und schreibt sie in `finds.txt`.
- Die Finder lesen nur, was der Server ohnehin schickt. Meldungen stehen nur in deinem eigenen Chat.

0.30: Auto Mace schlägt weiter.
- Vorher war nach dem ersten Schlag Schluss, bis du wieder mindestens 3 Blöcke tief gefallen bist. Jetzt bleibt Auto Mace am Gegner, bis er tot oder weg ist, du selbst einen anderen Slot wählst oder das Modul aus ist („Keep Macing“, ab Werk an).
- Nach dem ersten Treffer reicht jeder Fall ab 1,5 Blöcken für den nächsten Smash, zum Beispiel nach Wind Burst.
- „Ground Hits“ (ab Werk an): dazwischen voll aufgeladene Schläge vom Boden oder aus einem Sprung, etwa alle 1,6 Sekunden.
- „Swap Back“ wechselt erst zurück, wenn der Gegner weg ist. Ist „Keep Macing“ aus, wie bisher direkt nach dem Treffer.
- Schläge, die wegen der kurzen Unverwundbarkeit nach einem Treffer keinen Schaden machen würden, lässt Auto Mace aus.

0.31: Prime Chunk Finder, weniger Fehlalarme.
- Licht von Lava zählt nicht mehr als „Unnatural light“, egal ob sie auftaucht, fließt oder verschwindet.
- Lampen direkt neben Lava, zum Beispiel Laternen oder Fackeln, werden weiter gemeldet.

0.32: Grinch lässt sich jetzt auch unter Linux in ein laufendes Minecraft laden.
- Neuer `grinch-inject-linux` in `injectebles/`: über die Attach-Schnittstelle von Java (Unix-Socket und Signal, wie `jcmd`), ohne Wine. Holt die neueste Mod selbst und prüft SHA-256.
- Die Windows-Datei heißt weiter `Grinch.exe`.

0.33: Auto Mace trifft zuverlässig.
- Neu „Aim Help“ (ab Werk an): dreht die Kamera für den Schlag zum Gegner. Vorher passierte ohne „Silent Aim“ gar nichts, wenn das Fadenkreuz nicht genau auf dem Gegner war.
- Bei schnellen Stürzen prüft Auto Mace jedes Bild, ob der Gegner getroffen werden kann, nicht nur 20-mal pro Sekunde.
- „Trigger“ heißt jetzt „Auto Hit“. Ist es aus, musst du selbst schlagen. Grinch sagt das beim Einschalten.
- „Stun Slam“ auf „Hold Key“ ohne belegte Taste läuft jetzt immer statt nie.

![Finder](bilder/finder.png)

## Grinch.exe
![Fenster](bilder/exe.png)

1. Minecraft 1.21.11 mit Fabric starten (ohne Grinch im Ordner `mods`).
2. EXE aus `injectebles/` starten. Das Spiel erscheint dort von selbst.
3. „Grinch laden“ drücken.
4. In einer Welt Rechte Shift drücken.

Wer lieber die Mod nimmt, drückt „Neueste Mod-Datei (.jar) herunterladen“ und legt die Datei aus den Downloads in den Ordner `mods`. Dafür muss kein Minecraft laufen. Nur einen der beiden Wege benutzen.

Die EXE aktualisiert sich selbst, beim Start und vor jedem Laden. In einem Minecraft, in dem Grinch schon läuft, gilt die neue Version erst nach dessen Neustart. Die EXEs bis 0.22 können das noch nicht: `Grinch.exe` einmal neu herunterladen.

## grinch-inject-linux
Für Linux, wenn du in ein schon laufendes Minecraft laden willst, ohne die Mod in `mods` zu legen.

1. Minecraft 1.21.11 mit Fabric starten (ohne Grinch im Ordner `mods`).
2. Im Terminal `./grinch-inject-linux` starten. Es findet das Spiel selbst (mehrere: `--pid <N>`, Liste mit `--list`).
3. In einer Welt Rechte Shift drücken.

Es lädt die neueste Mod von GitHub, prüft SHA-256 und legt sie unter `~/.cache/grinch` ab; ohne Internet nimmt es die zuletzt geladene. Mit `--jar <datei>` nimmt es eine bestimmte JAR. Gleiche Attach-Schnittstelle wie `jcmd`; ein Minecraft mit `-XX:+DisableAttachMechanism` lehnt ab. Normalerweise reicht unter Linux die Mod in `mods` — dann brauchst du das nicht.

## Auto-Update
- Grinch prüft bei jedem Spielstart `jars/latest.properties` in diesem Repo, lädt eine neuere JAR, prüft SHA-256, Version und Minecraft-Version und ersetzt sich im Mods-Ordner. Aktiv wird sie nach einem Neustart.
- Abschalten: `autoUpdate=false` in `config/grinch/updater.properties` der Instanz.
- Privates Repo: Lese-Token (Fine-grained, nur dieses Repo, nur `Contents: Read-only`) in `~/.config/grinch/github-token` ablegen. Den Token nie ins Repo legen. Ist das Repo öffentlich, ist kein Token nötig.
- Wer in dieses Repo pushen darf, kann Code auf allen Rechnern ausführen, die Auto-Update oder `Grinch.exe` nutzen.

## Neue Version veröffentlichen
1. `GRINCH_VERSION` in `quellcode/CMakeLists.txt` erhöhen.
2. `quellcode/release.sh` ausführen.
3. Committen und auf `main` pushen.
