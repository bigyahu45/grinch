#!/usr/bin/env bash
set -euo pipefail
src="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
jars="$src/../jars"
version="$(sed -n 's/^set(GRINCH_VERSION "\(.*\)")$/\1/p' "$src/CMakeLists.txt")"
[[ "$version" =~ ^[0-9]+(\.[0-9]+)*$ ]] || { echo "GRINCH_VERSION fehlt in CMakeLists.txt" >&2; exit 1; }
work="$(mktemp -d)"
echo "Baue Grinch $version in $work"
manifest="version=$version"$'\n'"minecraft=1.21.11"$'\n'
for entry in release:Release debug:RelWithDebInfo; do
  variant="${entry%%:*}"
  cmake -S "$src" -B "$work/$variant" -G Ninja -DCMAKE_BUILD_TYPE="${entry##*:}" >/dev/null
  cmake --build "$work/$variant"
  ctest --test-dir "$work/$variant" --output-on-failure -E '^activity_ui_config$'
  file="grinch-$version-$variant.jar"
  cp "$work/$variant/grinch-fabric-1.21.11-linux.jar" "$jars/$file"
  manifest+="$variant.file=$file"$'\n'"$variant.sha256=$(sha256sum "$jars/$file" | cut -d' ' -f1)"$'\n'
done
printf '%s' "$manifest" > "$jars/latest.properties"
(cd "$jars" && sha256sum grinch-*.jar > SHA256SUMS.txt)
echo "Fertig. Zum Veroeffentlichen: git add -A && git commit -m \"$version\" && git push"
