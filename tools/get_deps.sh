#!/bin/sh
# Downloads what the build takes (SDL3, miniz, the HD pack and NicoEngine,
# listed in third_party/deps.txt) into third_party/downloads, with retries, and
# checks their SHA256: the same as tools/get_deps.bat, for build_linux.sh and
# build_mac.sh. The ROM tools and the recompiler are NicoEngine's, read from its
# archive here (tools/nico_tools.py), and CMake then builds from these copies.
# If a download keeps failing, save the file with a browser into
# third_party/downloads/ with the same name and run the build again.
set -e
cd "$(dirname "$0")/.."
DL=third_party/downloads
mkdir -p "$DL"

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -d' ' -f1
    else
        shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

command -v curl >/dev/null 2>&1 || { echo "curl not found: install it with your package manager." >&2; exit 1; }
FAILED=
while read -r name file url hash rest; do
    case "$name" in ''|'#'*) continue ;; esac
    f=$DL/$file
    if [ -f "$f" ]; then
        [ "$(sha256 "$f")" = "$hash" ] && continue
        echo "$file in $DL is incomplete or damaged: downloading it again"
        rm -f "$f"
    fi
    echo "Downloading $name ($file)"
    if ! curl -fL --retry 5 --retry-delay 3 --connect-timeout 30 --progress-bar -o "$f.part" "$url"; then
        rm -f "$f.part"
        echo "Could not download $url" >&2
        FAILED=1
        continue
    fi
    if [ "$(sha256 "$f.part")" != "$hash" ]; then
        rm -f "$f.part"
        echo "$file was downloaded but its SHA256 is not the expected one (a proxy page instead of the file?)" >&2
        FAILED=1
        continue
    fi
    mv -f "$f.part" "$f"
done < third_party/deps.txt
if [ -n "$FAILED" ]; then
    echo "Some files could not be downloaded (see above). Download them with your browser," >&2
    echo "put them in $DL/ keeping the file name, and run the build again." >&2
    exit 1
fi
