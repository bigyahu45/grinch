#!/usr/bin/env bash
set -euo pipefail
src="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
jars="$src/../jars"
version="$(sed -n 's/^set(GRINCH_VERSION "\(.*\)")$/\1/p' "$src/CMakeLists.txt")"
[[ "$version" =~ ^[0-9]+(\.[0-9]+)*$ ]] || { echo "GRINCH_VERSION fehlt in CMakeLists.txt" >&2; exit 1; }
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
echo "Baue Grinch $version in $work"
skip='^activity_ui_config$'

build() {
  cmake -S "$src" -B "$work/$1" -G Ninja -DCMAKE_BUILD_TYPE="$2" >/dev/null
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

manifest="version=$version"$'\n'"minecraft=1.21.11"$'\n'
for variant in release debug; do
  file="grinch-$version-$variant.jar"
  cp "$work/$variant/grinch-fabric-1.21.11-linux.jar" "$jars/$file"
  manifest+="$variant.file=$file"$'\n'"$variant.sha256=$(sha256sum "$jars/$file" | cut -d' ' -f1)"$'\n'
done
printf '%s' "$manifest" > "$jars/latest.properties"
(cd "$jars" && sha256sum grinch-*.jar > SHA256SUMS.txt)
echo "Fertig. Zum Veroeffentlichen: git add -A && git commit -m \"$version\" && git push"
