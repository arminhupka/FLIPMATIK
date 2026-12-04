#!/usr/bin/env bash
# Buduje FLIPMATIK (Standalone + VST3) na macOS (universal: arm64 + x86_64)
# i kopiuje gotowe pliki do dist/mac.
#
# Build do wysylki (build/release) ma wkompilowana licencje Producersources:
#   PS_LICENSE_V2=1, PS_LICENSE_SECRET=<z env>, BUILD_TESTING=OFF (bez bypassu licencji).
# Testy (ctest) buduja sie osobno w build/test z BUILD_TESTING=ON i NIGDY nie trafiaja do dist.
#
# Uzycie:  PS_LICENSE_SECRET=... ./build-mac.sh [--test] [--clean]
#   --test   dodatkowo zbuduj i odpal ctest w osobnym katalogu build/test
#   --clean  usun katalogi buildow przed budowaniem
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")"
ROOT="$PWD"
RELEASE_DIR="$ROOT/build/release"
TEST_DIR="$ROOT/build/test"
OUT="$ROOT/dist/mac"

RUN_TESTS=0
CLEAN=0
for arg in "$@"; do
  case "$arg" in
    --test) RUN_TESTS=1 ;;
    --skip-tests) ;; # zachowane dla zgodnosci: testy sa teraz domyslnie wylaczone
    --clean) CLEAN=1 ;;
    *) echo "Nieznany argument: $arg" >&2; exit 1 ;;
  esac
done

command -v cmake >/dev/null || { echo "Nie znaleziono cmake (wymagany 3.22+). brew install cmake" >&2; exit 1; }
command -v xcodebuild >/dev/null || { echo "Brak Xcode / Command Line Tools: xcode-select --install" >&2; exit 1; }

# Sekret licencji tylko ze zmiennej srodowiskowej - nie trzymamy go w repo.
if [ -z "${PS_LICENSE_SECRET:-}" ]; then
  echo "Brak PS_LICENSE_SECRET. Ustaw sekret licencji i uruchom ponownie:" >&2
  echo "  PS_LICENSE_SECRET=... ./build-mac.sh" >&2
  exit 1
fi

if [ "$CLEAN" = 1 ]; then rm -rf "$RELEASE_DIR" "$TEST_DIR"; fi

JOBS="$(sysctl -n hw.ncpu)"
COMMON=(
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
  -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
)

# ---------------------------------------------------------------- build do wysylki
echo "==> Konfiguracja (release, licencja V2, bez hooka testowego)"
CFG_LOG="$(mktemp)"
trap 'rm -f "$CFG_LOG"' EXIT
cmake -S . -B "$RELEASE_DIR" "${COMMON[@]}" \
  -DBUILD_TESTING=OFF \
  -DPS_LICENSE_V2=1 \
  -DPS_LICENSE_SECRET="$PS_LICENSE_SECRET" 2>&1 | tee "$CFG_LOG"

# Obie linie musza byc w outpucie configure - inaczej flagi nie dotarly do kompilatora.
for line in "license: PS_LICENSE_V2=1" "license: no test hook (BUILD_TESTING=OFF) - shippable"; do
  grep -qF -- "$line" "$CFG_LOG" || { echo "BLAD: brak w configure: '$line' - build niepoprawny" >&2; exit 1; }
done

echo "==> Budowanie (release)"
cmake --build "$RELEASE_DIR" --config Release --parallel "$JOBS" \
  --target FLIPMATIK_Standalone FLIPMATIK_VST3

ART="$RELEASE_DIR/FLIPMATIK_artefacts/Release"
APP="$ART/Standalone/FLIPMATIK.app"
VST3="$ART/VST3/FLIPMATIK.vst3"
[ -d "$APP" ]  || { echo "Brak po buildzie: $APP" >&2; exit 1; }
[ -d "$VST3" ] || { echo "Brak po buildzie: $VST3" >&2; exit 1; }

# Weryfikacja binarek: domyslny sekret klienta ("test1") nie moze byc w srodku,
# a nasz sekret musi byc.
echo "==> Weryfikacja licencji w binarkach"
for bin in "$VST3/Contents/MacOS/FLIPMATIK" "$APP/Contents/MacOS/FLIPMATIK"; do
  [ -f "$bin" ] || { echo "Brak binarki: $bin" >&2; exit 1; }
  if [ "$(strings "$bin" | grep -c test1 || true)" != 0 ]; then
    echo "BLAD: w $bin jest domyslny sekret 'test1' - flagi licencji nie weszly" >&2
    exit 1
  fi
  if [ "$(strings "$bin" | grep -cF -- "$PS_LICENSE_SECRET" || true)" = 0 ]; then
    echo "BLAD: w $bin nie ma sekretu z PS_LICENSE_SECRET" >&2
    exit 1
  fi
done

rm -rf "$OUT"
mkdir -p "$OUT/Standalone" "$OUT/VST3"
# ditto zachowuje atrybuty i symlinki bundli
ditto "$APP" "$OUT/Standalone/FLIPMATIK.app"
ditto "$VST3" "$OUT/VST3/FLIPMATIK.vst3"
cp Assets/Fonts/*.txt "$OUT/" 2>/dev/null || true

# Podpis ad-hoc (lokalne uruchamianie; do dystrybucji uzyj Developer ID + notaryzacji)
codesign --force --deep --sign - "$OUT/Standalone/FLIPMATIK.app"
codesign --force --deep --sign - "$OUT/VST3/FLIPMATIK.vst3"

# ---------------------------------------------------------------- testy (opcjonalnie)
if [ "$RUN_TESTS" = 1 ]; then
  echo "==> Testy (osobny build: $TEST_DIR, BUILD_TESTING=ON)"
  cmake -S . -B "$TEST_DIR" "${COMMON[@]}" -DBUILD_TESTING=ON
  cmake --build "$TEST_DIR" --config Release --parallel "$JOBS" \
    --target FLIPMATIKTransportTest FLIPMATIKEditorTest FLIPMATIKSpectralTest
  ctest --test-dir "$TEST_DIR" -C Release --output-on-failure
fi

echo
echo "Gotowe: $OUT"
find "$OUT" -maxdepth 2 | sed "s|^$ROOT/|  |"
