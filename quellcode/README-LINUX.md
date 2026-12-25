# Grinch für Linux (Omarchy / Arch) – Fabric 1.21.11

Port der Windows-Version auf Linux x86_64. Gebaut wird nur der Fabric-Mod (`grinch-fabric-1.21.11-linux.jar`).
Der Windows-Launcher (`Grinch.exe`, Injection, DX11-Overlay) gibt es unter Linux nicht.

## Installieren
1. Java 21: `sudo pacman -S jdk21-openjdk`
2. Minecraft 1.21.11 mit Fabric Loader >= 0.19.2 (z. B. Prism Launcher) einmal starten, dann schließen.
3. JAR in den `mods`-Ordner der Instanz legen (Prism: Instanz -> Ordner -> `.minecraft/mods`; Standard-Launcher: `~/.minecraft/mods`).
4. Starten, **Rechte Shift** öffnet das Menü.

Einstellungen/Profile: `~/.local/share/Grinch` (oder `$XDG_DATA_HOME/Grinch`).
Debug: `GRINCH_DEBUG=1` vor dem Start -> `~/.local/share/Grinch/debug.log`.
Entfernen: JAR löschen (optional `~/.local/share/Grinch` und `<instanz>/config/grinch`).

## Selbst bauen
    sudo pacman -S --needed base-devel cmake ninja jdk21-openjdk libglvnd
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build --output-on-failure
Ergebnis: `build/grinch-fabric-1.21.11-linux.jar`. Liegen Fabric-Loader/Mixin-Jars in einem Launcher-`libraries`-Ordner,
werden sie automatisch genutzt (sonst `-DGRINCH_FABRIC_LOADER_JAR=... -DGRINCH_FABRIC_MIXIN_JAR=...`);
ohne sie wird gegen Compile-Stubs aus `fabric/stubs` gebaut (nicht im JAR enthalten).

## Was geändert wurde
- Pfade: `%LOCALAPPDATA%` -> XDG; Schriften: Segoe UI -> Inter / Noto Sans / DejaVu / Liberation aus `/usr/share/fonts`.
- Fenster-Hook: Win32-WndProc + ImGui-Win32-Backend -> GLFW-Callback-Kette (`internal/glfw_input.cpp`), die GLFW-Funktionen
  kommen von LWJGL (`GLFW.Functions`), damit dieselbe GLFW-Instanz wie im Spiel benutzt wird.
- Windows-API (`windows.h`, wgl, HWND, MessageBeep) entfernt; Beep -> `pw-play`/`paplay`.
- Native Bibliothek: `libgrinch-fabric-native.so` (im JAR unter `native/linux-x86_64/`).

## Bekannte Grenzen
- Im echten Spiel nur im Einzelspieler mit Software-Rendering (Xvfb) getestet, nicht mit echter Grafikkarte und nicht auf Servern. Nur x86_64.
- `activity_ui_config` (ctest) schlägt auch unabhängig vom Port fehl: die Sperre für Welt-Module liegt nur im Menü, nicht im Client-Kern.
- Native Wayland-GLFW wird nicht gesondert behandelt; Standard ist XWayland.
