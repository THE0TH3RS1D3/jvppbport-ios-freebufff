#!/bin/bash
# JVPPBPort, iOS build: downloads SDL3 (checked by its SHA-256) and builds
# SDL3.framework from its own Xcode project, for the iOS device, the iOS
# Simulator, or both.
#
# Usage: build-sdl.sh [iphoneos|iphonesimulator|all]   (default: all)
# Needs macOS with Xcode (xcodebuild).
#
# The frameworks and the public SDL3 headers go to build-JVPPBPort-ios/sdl/:
#   sdl/iphoneos/SDL3.framework
#   sdl/iphonesimulator/SDL3.framework
#   sdl/include/SDL3/*.h
# The Xcode project's Run Script phase calls this with $PLATFORM_NAME; the
# first build takes a few minutes (SDL3 is built once per platform).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SDL_VERSION="3.4.22"
SDL_SHA256="60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427"

OUT="$ROOT/build-JVPPBPort-ios/sdl"
TAR="$OUT/SDL3-$SDL_VERSION.tar.gz"
SRC="$OUT/SDL3-$SDL_VERSION"
WANT="${1:-all}"

if [ "$WANT" = "all" ]; then
    PLATFORMS="iphoneos iphonesimulator"
else
    PLATFORMS="$WANT"
fi

mkdir -p "$OUT"

if [ ! -d "$SRC/Xcode/SDL/SDL.xcodeproj" ]; then
    if [ ! -f "$TAR" ]; then
        echo "Downloading SDL3 $SDL_VERSION..."
        curl -sSL -o "$TAR.tmp" "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-$SDL_VERSION.tar.gz"
        echo "$SDL_SHA256  $TAR.tmp" | shasum -a 256 -c --quiet
        mv "$TAR.tmp" "$TAR"
    fi
    tar xzf "$TAR" -C "$OUT"
fi

# SDL's Xcode project has no shared schemes. Add an SDL3 scheme for its
# SDL3.framework target (target id from SDL 3.4.22's project.pbxproj) so
# xcodebuild -scheme SDL3 also works on a fresh checkout, such as CI.
SCHEME_DIR="$SRC/Xcode/SDL/SDL.xcodeproj/xcshareddata/xcschemes"
if [ ! -f "$SCHEME_DIR/SDL3.xcscheme" ]; then
    mkdir -p "$SCHEME_DIR"
    cat > "$SCHEME_DIR/SDL3.xcscheme" <<'XSCHEME'
<?xml version="1.0" encoding="UTF-8"?>
<Scheme
   LastUpgradeVersion = "1500"
   version = "1.7">
   <BuildAction
      parallelizeBuildables = "YES"
      buildImplicitDependencies = "YES">
      <BuildActionEntries>
         <BuildActionEntry
            buildForTesting = "YES"
            buildForRunning = "YES"
            buildForProfiling = "YES"
            buildForArchiving = "YES"
            buildForAnalyzing = "YES">
            <BuildableReference
               BuildableIdentifier = "primary"
               BlueprintIdentifier = "BECDF5FE0761BA81005FE872"
               BuildableName = "SDL3.framework"
               BlueprintName = "SDL3"
               ReferencedContainer = "container:SDL.xcodeproj">
            </BuildableReference>
         </BuildActionEntry>
      </BuildActionEntries>
   </BuildAction>
   <TestAction
      buildConfiguration = "Release"
      selectedDebuggerIdentifier = "Xcode.DebuggerFoundation.Debugger.LLDB"
      selectedLauncherIdentifier = "Xcode.DebuggerFoundation.Launcher.LLDB"
      shouldUseLaunchSchemeArgsEnv = "YES">
      <Testables>
      </Testables>
   </TestAction>
   <LaunchAction
      buildConfiguration = "Release"
      selectedDebuggerIdentifier = "Xcode.DebuggerFoundation.Debugger.LLDB"
      selectedLauncherIdentifier = "Xcode.DebuggerFoundation.Launcher.LLDB"
      launchStyle = "0"
      useCustomWorkingDirectory = "NO"
      ignoresPersistentStateOnLaunch = "NO"
      debugDocumentVersioning = "YES"
      debugServiceExtension = "internal"
      allowLocationSimulation = "YES">
   </LaunchAction>
   <ProfileAction
      buildConfiguration = "Release"
      shouldUseLaunchSchemeArgsEnv = "YES"
      savedToolIdentifier = ""
      useCustomWorkingDirectory = "NO"
      debugDocumentVersioning = "YES">
   </ProfileAction>
   <AnalyzeAction
      buildConfiguration = "Release">
   </AnalyzeAction>
   <ArchiveAction
      buildConfiguration = "Release"
      revealArchiveInOrganizer = "YES">
   </ArchiveAction>
</Scheme>
XSCHEME
fi

# The public headers the port's C code is compiled against.
if [ ! -f "$OUT/include/SDL3/SDL.h" ]; then
    rm -rf "$OUT/include"
    mkdir -p "$OUT/include"
    cp -R "$SRC/include/SDL3" "$OUT/include/SDL3"
fi

for platform in $PLATFORMS; do
    DEST="$OUT/$platform/SDL3.framework"
    if [ -f "$DEST/SDL3" ]; then
        echo "SDL3.framework for $platform is already built."
        continue
    fi
    case "$platform" in
        iphoneos) DESTINATION="generic/platform=iOS" ;;
        iphonesimulator) DESTINATION="generic/platform=iOS Simulator" ;;
        *) echo "Unknown platform: $platform (use iphoneos, iphonesimulator or all)" >&2; exit 1 ;;
    esac
    ARCHIVE="$OUT/archive-$platform"
    LOG="$OUT/build-$platform.log"
    rm -rf "$ARCHIVE"
    mkdir -p "$ARCHIVE"
    echo "Building SDL3.framework for $platform (log: $LOG)..."
    if ! xcodebuild archive \
        -project "$SRC/Xcode/SDL/SDL.xcodeproj" \
        -scheme SDL3 \
        -configuration Release \
        -destination "$DESTINATION" \
        -archivePath "$ARCHIVE/SDL3.xcarchive" \
        -derivedDataPath "$OUT/DerivedData-$platform" \
        ONLY_ACTIVE_ARCH=NO \
        BUILD_LIBRARY_FOR_DISTRIBUTION=YES \
        SKIP_INSTALL=NO \
        CODE_SIGNING_ALLOWED=NO \
        CODE_SIGNING_REQUIRED=NO \
        CODE_SIGN_IDENTITY="" \
        > "$LOG" 2>&1; then
        echo "SDL3's build failed; the end of $LOG:" >&2
        tail -30 "$LOG" >&2
        exit 1
    fi
    FRAMEWORK="$ARCHIVE/SDL3.xcarchive/Products/Library/Frameworks/SDL3.framework"
    if [ ! -f "$FRAMEWORK/SDL3" ]; then
        echo "SDL3's archive has no SDL3.framework ($FRAMEWORK missing)" >&2
        exit 1
    fi
    mkdir -p "$OUT/$platform"
    rm -rf "$DEST"
    cp -R "$FRAMEWORK" "$DEST"
    echo "Built $DEST"
done
