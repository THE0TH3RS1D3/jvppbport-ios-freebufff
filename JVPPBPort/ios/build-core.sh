#!/bin/bash
# JVPPBPort, iOS build: builds the game's C code and generated data tables as
# a static library for the iOS device or Simulator (arm64 and/or x86_64).
# Called by the Xcode project's "Build JVPPBPort core" Run Script phase (and
# by `make ios` through xcodebuild); needs macOS with Xcode.
#
#   IOS_SDK=iphoneos|iphonesimulator   (default iphoneos)
#   IOS_ARCHS="arm64 ..."              (default arm64)
#   IOS_MIN=15.0                       (deployment target)
#   IOS_BUILD=<repo>/build-JVPPBPort-ios
#   IOS_OBJ=<IOS_BUILD>/obj/<sdk>      object directory (also holds the cache stamp)
#   IOS_OUT=<output>                   (default <IOS_BUILD>/libJVPPBPortCore.a)
#
# The same pipeline as JVPPBPort/Makefile: the game's C files go through
# pret's preproc (charmap.txt) and portrewrite.py; the port's own files are
# compiled as they are; the generated Linux assembly in JVPPBPort/gen is
# translated to Mach-O assembly by machosyms.py. ram_syms.s is filtered
# through winsyms.py first, leaving out the variables the C code defines.
# RetroAchievements' library (JVPPBPort/rcheevos) and gen/ram_map.c are built
# too, as in the other builds.
# The output is libJVPPBPortCore.a with SDL's main entry point (platform.c's
# main through <SDL3/SDL_main.h>); the Xcode project links it with SDL3.
#
# The build is cached: if no source (or this script) changed since the last
# build for the same SDK and architectures, the existing library is kept.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
IOS_SDK="${IOS_SDK:-iphoneos}"
IOS_ARCHS="${IOS_ARCHS:-arm64}"
IOS_MIN="${IOS_MIN:-15.0}"
IOS_BUILD="${IOS_BUILD:-$ROOT/build-JVPPBPort-ios}"
IOS_OBJ="${IOS_OBJ:-$IOS_BUILD/obj/$IOS_SDK}"
IOS_OUT="${IOS_OUT:-$IOS_BUILD/libJVPPBPortCore.a}"
SDL_INC="$IOS_BUILD/sdl/include"
PYTHON="${PYTHON:-python3}"
GEN="JVPPBPort/gen"
TOOLS="JVPPBPort/tools"
RC_DIR="JVPPBPort/rcheevos"

cd "$ROOT"

if [ ! -f "$SDL_INC/SDL3/SDL.h" ]; then
    echo "error: SDL3 headers are missing at $SDL_INC (run JVPPBPort/ios/build-sdl.sh first)" >&2
    exit 1
fi

# pret's preproc turns the game's text strings into the port's own encoding.
# Build it as a native Mac tool, not as an iOS program: this Xcode script phase
# exports iOS build settings (SDKROOT, ARCHS, ...) that must not reach the
# host compiler. Sign it ad hoc so it also runs on Apple Silicon.
if [ "$(uname -s)" = "Darwin" ]; then
    env -u SDKROOT -u ARCHS -u IPHONEOS_DEPLOYMENT_TARGET \
        make -s -C tools/preproc CXX="xcrun --sdk macosx clang++" LDFLAGS=
    codesign --force --sign - tools/preproc/preproc
else
    make -s -C tools/preproc
fi

# Cache key: everything that goes into the library, the settings, this script.
SRC_HASH=$(
    {
        find src JVPPBPort/src JVPPBPort/include JVPPBPort/gen JVPPBPort/rcheevos JVPPBPort/tools tools/preproc include \
            -type f \( -name '*.c' -o -name '*.h' -o -name '*.s' -o -name '*.py' -o -name '*.cpp' -o -name 'Makefile' \) -print
        echo charmap.txt
    } | LC_ALL=C sort | while IFS= read -r f; do shasum -a 1 "$f"; done | shasum -a 1 | awk '{print $1}'
)
STAMP_KEY="$IOS_SDK|$IOS_ARCHS|$IOS_MIN|$SRC_HASH|$(shasum -a 1 "$0" | awk '{print $1}')|$(shasum -a 1 "$SDL_INC/SDL3/SDL.h" | awk '{print $1}')"
if [ -f "$IOS_OUT" ] && [ -f "$IOS_OBJ/.stamp" ] && [ "$(cat "$IOS_OBJ/.stamp")" = "$STAMP_KEY" ]; then
    exit 0
fi

SDK_PATH="$(xcrun --sdk "$IOS_SDK" --show-sdk-path)"
CLANG="$(xcrun --sdk "$IOS_SDK" --find clang)"
NM="$(xcrun --sdk "$IOS_SDK" --find nm)"
LIBTOOL="$(xcrun --sdk "$IOS_SDK" --find libtool 2>/dev/null || echo /usr/bin/libtool)"
LIPO="$(xcrun --sdk "$IOS_SDK" --find lipo 2>/dev/null || echo /usr/bin/lipo)"

rm -rf "$IOS_OBJ"
mkdir -p "$IOS_OBJ"

WARN_FLAGS="-Wno-attributes -Wno-unknown-warning-option -Wno-incompatible-pointer-types -Wno-int-conversion \
 -Wno-implicit-function-declaration -Wno-return-mismatch -Wno-builtin-declaration-mismatch \
 -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast -Wno-deprecated-declarations"
CFLAGS="-O2 -g -ffunction-sections -fno-strict-aliasing -fwrapv -fcommon -fsigned-char -ffp-contract=off $WARN_FLAGS"
CPPFLAGS_PORT="-DJVPPBPORT -DJVPPBPORT_IOS=1 -iquote include -I JVPPBPort/include -I $RC_DIR/include -I $SDL_INC"
GEN_ASM="rom_1 rom_2 sound_data sound_data_2 rom_fixups"

game_srcs=$(ls src/*.c | grep -v '^src/agb_sram\.c$')
port_srcs=$(ls JVPPBPort/src/*.c)
rc_srcs=$(find "$RC_DIR/src" -name '*.c' | LC_ALL=C sort)

for arch in $IOS_ARCHS; do
    if [ "$IOS_SDK" = "iphonesimulator" ]; then
        TARGET="$arch-apple-ios$IOS_MIN-simulator"
    else
        TARGET="$arch-apple-ios$IOS_MIN"
    fi
    OBJ="$IOS_OBJ/$arch"
    mkdir -p "$OBJ/game" "$OBJ/port" "$OBJ/gen"

    echo "Compiling JVPPBPort core for $arch ($IOS_SDK)..."

    # RetroAchievements' library: plain C, no Lua, as in JVPPBPort/Makefile.
    for src in $rc_srcs; do
        rel=${src#"$RC_DIR/src/"}
        obj="$OBJ/rcheevos/${rel%.c}.o"
        mkdir -p "$(dirname "$obj")"
        "$CLANG" -O2 -g -ffunction-sections -fno-strict-aliasing -fwrapv -fsigned-char -ffp-contract=off \
            -std=gnu11 -target "$TARGET" -isysroot "$SDK_PATH" -I "$SDL_INC" -I "$RC_DIR/include" -I "$RC_DIR/src" \
            -DRC_DISABLE_LUA -DRC_STATIC -c "$src" -o "$obj"
    done

    # Game C files: preprocess (pret's preproc and portrewrite.py), then compile.
    for src in $game_srcs; do
        base=$(basename "$src" .c)
        "$CLANG" -E -target "$TARGET" -isysroot "$SDK_PATH" $CPPFLAGS_PORT -include jvppbport_layout.h \
            "$src" -o "$OBJ/game/$base.i"
        ./tools/preproc/preproc "$OBJ/game/$base.i" charmap.txt > "$OBJ/game/$base.pp0.c"
        "$PYTHON" "$TOOLS/portrewrite.py" "$base.c" "$OBJ/game/$base.pp0.c" "$OBJ/game/$base.pp.c"
        "$CLANG" $CFLAGS -target "$TARGET" -isysroot "$SDK_PATH" $CPPFLAGS_PORT \
            -c -x c "$OBJ/game/$base.pp.c" -o "$OBJ/game/$base.o"
    done

    # The port's own C files, including android.c's empty stubs and the
    # SDL_main entry point in platform.c.
    for src in $port_srcs; do
        base=$(basename "$src" .c)
        "$CLANG" $CFLAGS -target "$TARGET" -isysroot "$SDK_PATH" $CPPFLAGS_PORT \
            -c "$src" -o "$OBJ/port/$base.o"
    done

    # Generated C: ram_aliases.c has GNU-style inline asm naming gMain and its
    # aliases, so a Mach-O copy is made with the leading underscores C symbols
    # have on Apple platforms.
    sed -e 's/\.globl gMain_/.globl _gMain_/g' \
        -e 's/\.set gMain_/.set _gMain_/g' \
        -e 's/, gMain+%c0/, _gMain+%c0/g' \
        "$GEN/ram_aliases.c" > "$OBJ/gen/ram_aliases.c"
    "$CLANG" $CFLAGS -target "$TARGET" -isysroot "$SDK_PATH" $CPPFLAGS_PORT -include jvppbport_layout.h \
        -c "$OBJ/gen/ram_aliases.c" -o "$OBJ/gen/ram_aliases.o"
    "$CLANG" $CFLAGS -target "$TARGET" -isysroot "$SDK_PATH" $CPPFLAGS_PORT -include jvppbport_layout.h \
        -c "$GEN/wrap_rows.c" -o "$OBJ/gen/wrap_rows.o"
    # The GBA RAM variable map for RetroAchievements (retromem.c).
    "$CLANG" $CFLAGS -target "$TARGET" -isysroot "$SDK_PATH" $CPPFLAGS_PORT -include jvppbport_layout.h \
        -c "$GEN/ram_map.c" -o "$OBJ/gen/ram_map.o"

    # Generated data tables as Mach-O assembly (machosyms.py adds the leading
    # underscores of C symbols and translates the section directives).
    for name in $GEN_ASM; do
        "$PYTHON" "$TOOLS/machosyms.py" "$GEN/$name.s" "$OBJ/gen/$name.s"
        "$CLANG" -target "$TARGET" -isysroot "$SDK_PATH" -c -x assembler \
            "$OBJ/gen/$name.s" -o "$OBJ/gen/$name.o"
    done

    # RAM variables the C code doesn't define (the rest come from the C
    # objects, as on Windows: winsyms.py leaves them out of ram_syms).
    : > "$OBJ/defined.txt"
    for o in "$OBJ"/game/*.o "$OBJ"/port/*.o "$OBJ/gen/ram_aliases.o" "$OBJ/gen/wrap_rows.o"; do
        # -g gives external symbols; undefined ones have no address (2 fields),
        # defined ones and common symbols ("C") have 3. Don't rely on -U here:
        # nm versions differ on whether common symbols count as defined.
        "$NM" -g "$o" 2>/dev/null | awk 'NF >= 3 && $2 != "U" && $2 != "u" { print $NF }' | sed 's/^_//' >> "$OBJ/defined.txt"
    done
    LC_ALL=C sort -u "$OBJ/defined.txt" -o "$OBJ/defined.txt"
    "$PYTHON" "$TOOLS/winsyms.py" "$GEN/ram_syms.s" "$OBJ/defined.txt" "$OBJ/gen/ram_syms_filtered.s"
    "$PYTHON" "$TOOLS/machosyms.py" "$OBJ/gen/ram_syms_filtered.s" "$OBJ/gen/ram_syms.s"
    "$CLANG" -target "$TARGET" -isysroot "$SDK_PATH" -c -x assembler \
        "$OBJ/gen/ram_syms.s" -o "$OBJ/gen/ram_syms.o"
done

# Fingerprint of the program (gPortBuildId, gamedata.c): the table pictures
# made at first start are retaken when it changes. Made from the objects
# (in a fixed order, relative to IOS_OBJ, so the build folder's path doesn't
# matter for a single architecture).
BUILD_ID=$(cd "$IOS_OBJ" && find . -name '*.o' | LC_ALL=C sort | xargs cat | shasum -a 1 | cut -c1-40)

ARCHIVES=()
for arch in $IOS_ARCHS; do
    if [ "$IOS_SDK" = "iphonesimulator" ]; then
        TARGET="$arch-apple-ios$IOS_MIN-simulator"
    else
        TARGET="$arch-apple-ios$IOS_MIN"
    fi
    OBJ="$IOS_OBJ/$arch"
    printf 'const char gPortBuildId[64] = "%s";\n' "$BUILD_ID" > "$OBJ/gen/build_id.c"
    "$CLANG" $CFLAGS -target "$TARGET" -isysroot "$SDK_PATH" $CPPFLAGS_PORT \
        -c "$OBJ/gen/build_id.c" -o "$OBJ/gen/build_id.o"
    find "$OBJ" -name '*.o' -print0 | \
        xargs -0 "$LIBTOOL" -static -o "$OBJ/libJVPPBPortCore.a"
    ARCHIVES+=("$OBJ/libJVPPBPortCore.a")
done

mkdir -p "$(dirname "$IOS_OUT")"
if [ "${#ARCHIVES[@]}" -eq 1 ]; then
    cp "${ARCHIVES[0]}" "$IOS_OUT"
else
    "$LIPO" -create -output "$IOS_OUT" "${ARCHIVES[@]}"
fi
printf '%s' "$STAMP_KEY" > "$IOS_OBJ/.stamp"
echo "Built $IOS_OUT"
