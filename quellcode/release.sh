#!/usr/bin/env bash
set -euo pipefail
src="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
jars="$src/../jars"
inject="$src/../injectebles"
version="$(sed -n 's/^set(GRINCH_VERSION "\(.*\)")$/\1/p' "$src/CMakeLists.txt")"
[[ "$version" =~ ^[0-9]+(\.[0-9]+)*$ ]] || { echo "GRINCH_VERSION fehlt in CMakeLists.txt" >&2; exit 1; }
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
echo "Baue Grinch $version in $work"
skip=''

# the Windows library first: both JARs contain it
jdk="$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")"
windows() {
  cmake -S "$src/windows" -B "$work/$1" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$src/windows/toolchain.cmake" "$2" >/dev/null
  cmake --build "$work/$1" -j "$(nproc)"
}
windows win "-DGRINCH_JNI_INCLUDE=$jdk/include" > "$work/win.log" 2>&1 ||
  { cat "$work/win.log"; echo "Windows-Build fehlgeschlagen (sudo pacman -S mingw-w64-gcc), nichts veroeffentlicht" >&2; exit 1; }

build() {
  cmake -S "$src" -B "$work/$1" -G Ninja -DCMAKE_BUILD_TYPE="$2" \
    -DGRINCH_WINDOWS_NATIVE="$work/win/grinch-fabric-native.dll" >/dev/null
  cmake --build "$work/$1" -j "$(( ($(nproc) + 1) / 2 ))"
  ctest --test-dir "$work/$1" -j "$(nproc)" --output-on-failure ${skip:+-E "$skip"}
}
# both variants at once; a failure in either one stops the release before jars/ is touched
build release Release > "$work/release.log" 2>&1 & release=$!
build debug RelWithDebInfo > "$work/debug.log" 2>&1 & debug=$!
ok=1
wait "$release" || { cat "$work/release.log"; ok=0; }
wait "$debug" || { cat "$work/debug.log"; ok=0; }
[[ $ok == 1 ]] || { echo "Build oder Tests fehlgeschlagen, nichts veroeffentlicht" >&2; exit 1; }
grep -h 'tests passed' "$work"/*.log

windows exe "-DGRINCH_JAR=$work/release/grinch-fabric-1.21.11.jar" > "$work/exe.log" 2>&1 ||
  { cat "$work/exe.log"; echo "Grinch.exe fehlgeschlagen, nichts veroeffentlicht" >&2; exit 1; }

manifest="version=$version"$'\n'"minecraft=1.21.11"$'\n'
for variant in release debug; do
  file="grinch-$version-$variant.jar"
  cp "$work/$variant/grinch-fabric-1.21.11.jar" "$jars/$file"
  manifest+="$variant.file=$file"$'\n'"$variant.sha256=$(sha256sum "$jars/$file" | cut -d' ' -f1)"$'\n'
done
mkdir -p "$inject"
cp "$work/exe/Grinch.exe" "$inject/Grinch.exe" # always this one name: it updates itself from here
manifest+="exe.sha256=$(sha256sum "$inject/Grinch.exe" | cut -d' ' -f1)"$'\n'
# the Linux injector (built in the release tree): loads Grinch into a running Minecraft without Wine
cp "$work/release/grinch-inject-linux" "$inject/grinch-inject-linux"
chmod +x "$inject/grinch-inject-linux"
manifest+="inject.linux.file=grinch-inject-linux"$'\n'"inject.linux.sha256=$(sha256sum "$inject/grinch-inject-linux" | cut -d' ' -f1)"$'\n'
printf '%s' "$manifest" > "$jars/latest.properties"
(cd "$jars" && sha256sum grinch-*.jar > SHA256SUMS.txt)
(cd "$inject" && sha256sum Grinch.exe grinch-inject-linux > SHA256SUMS.txt)
echo "Fertig. Zum Veroeffentlichen: git add -A && git commit -m \"$version\" && git push"
