#!/bin/sh
# Builds and runs the host-side core tests (parsing, paths, filtering, WebP).
# Needs a desktop C/C++ compiler and `qpm restore` (for the rapidjson headers).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT="${TMPDIR:-/tmp}/modeldownloader-tests"
mkdir -p "$OUT/webp"
WEBP="$ROOT/include/libwebp"
RAPIDJSON="$ROOT/extern/includes/beatsaber-hook/shared/rapidjson/include"
[ -d "$RAPIDJSON" ] || { echo "rapidjson headers not found, run 'qpm restore' first"; exit 1; }

objs=""
for src in $(cat "$ROOT/include/libwebp-decoder-sources.txt"); do
    obj="$OUT/webp/$(echo "$src" | tr '/' '_').o"
    if [ ! -f "$obj" ] || [ "$WEBP/$src" -nt "$obj" ]; then
        ${CC:-cc} -O2 -c -I"$WEBP" -I"$WEBP/src" "$WEBP/$src" -o "$obj"
    fi
    objs="$objs $obj"
done

${CXX:-c++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
    -I"$ROOT/include" -I"$WEBP/src" -I"$RAPIDJSON" \
    "$ROOT/tests/core_test.cpp" "$ROOT/src/Core/Model.cpp" "$ROOT/src/Core/ImageDecode.cpp" $objs \
    -lpthread -o "$OUT/core_test"
"$OUT/core_test" "$ROOT/tests/fixtures"

# Remote module (safety, semver, protocol, state, zip, qmod)
${CC:-cc} -O1 -g -c "$ROOT/include/zip/src/zip.c" -o "$OUT/zip.o"
${CXX:-c++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
    -I"$ROOT/tests/stubs" -I"$ROOT/include" -I"$RAPIDJSON" \
    "$ROOT/tests/remote_test.cpp" "$ROOT"/src/Remote/Safety.cpp "$ROOT"/src/Remote/Semver.cpp \
    "$ROOT"/src/Remote/Protocol.cpp "$ROOT"/src/Remote/State.cpp "$ROOT"/src/Remote/Zip.cpp "$ROOT"/src/Remote/QMod.cpp \
    "$OUT/zip.o" -lpthread -o "$OUT/remote_test"
"$OUT/remote_test"

if [ "$1" = "--online" ]; then
    # Integration test against the live API, linked against the system libcurl
    # (headers from the qpm libcurl package).
    LIBCURL=$(ls /usr/lib/*/libcurl*.so.4 /usr/lib/libcurl*.so.4 2>/dev/null | head -n 1)
    [ -n "$LIBCURL" ] || { echo "no system libcurl found"; exit 1; }
    ${CXX:-c++} -std=c++20 -O1 -g -Wall -DVERSION='"test"' \
        -I"$ROOT/tests/stubs" -I"$ROOT/include" -I"$ROOT/extern/includes" -I"$WEBP/src" -I"$RAPIDJSON" \
        "$ROOT/tests/integration_test.cpp" "$ROOT/src/Services/Services.cpp" "$ROOT/src/Utils/WebUtils.cpp" \
        $(ls "$ROOT"/src/Remote/*.cpp | grep -v RemoteGlue) "$OUT/zip.o" \
        "$ROOT/src/Core/Model.cpp" "$ROOT/src/Core/ImageDecode.cpp" $objs \
        "$LIBCURL" -lpthread -o "$OUT/integration_test"
    "$OUT/integration_test"
fi
