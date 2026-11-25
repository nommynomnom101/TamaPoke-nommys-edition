#!/bin/bash
# Builds the TamaPoke desktop emulator from the real firmware sources.
#
#   bash tools/emu/build.sh && tools/emu/tamapoke-emu
#
# Needs SDL2 (brew install sdl2 / apt install libsdl2-dev). Nothing else: the
# hardware is stubbed, so the Arduino toolchain is not required.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
cd "$HERE"
BOOT="${TAMAPOKE_AUTHORITY_BOOT:-0}"
GAMEPLAY="${TAMAPOKE_AUTHORITY_GAMEPLAY:-0}"

if ! command -v sdl2-config >/dev/null 2>&1; then
  echo "SDL2 not found. macOS: brew install sdl2   Debian: apt install libsdl2-dev" >&2
  exit 1
fi

# The Arduino build generates function prototypes for the .ino automatically;
# a plain g++ build does not, and the sketch calls plenty of functions before
# defining them. Regenerated every build so it can never go stale.
python3 genproto.py "$ROOT/TamaPoke.ino"

# .ino is C++ but g++ will not compile that extension
{ echo '#include "proto.h"'; cat "$ROOT/TamaPoke.ino"; } > sketch.cpp

STORAGE=(collection_stub.cpp)
if [ "$BOOT" = 1 ]; then
  STORAGE=(-Itests/sim_sd "$ROOT"/{boot_authority,collection,collection_migration,collection_migration_codec,pokemon_checkpoint,player_checkpoint,checkpoint_wire,save_authority,save_ownership,save_clock,legacy_save,pet_snapshot,pokemon_snapshot_codec}.cpp)
fi
if [ "$GAMEPLAY" = 1 ]; then STORAGE+=("$ROOT/gameplay_save.cpp" "$ROOT/ownership.cpp" "$ROOT/pedometer.cpp"); fi

g++ -std=c++17 -O1 -w \
  -I. -I"$ROOT" \
  -DSPRITE_DIR="\"$ROOT/tools/sdcard/mons\"" \
  -DTAMAPOKE_AUTHORITY_BOOT="$BOOT" \
  -DTAMAPOKE_AUTHORITY_GAMEPLAY="$GAMEPLAY" \
  $(sdl2-config --cflags) \
  -o tamapoke-emu \
  sketch.cpp wavout.cpp "$ROOT/gbsynth.cpp" "$ROOT/pet.cpp" "$ROOT/i18n.cpp" "$ROOT/party.cpp" "$ROOT/battle.cpp" "$ROOT/link.cpp" "$ROOT/save.cpp" "$ROOT/wild.cpp" "$ROOT/collection_codec.cpp" "$ROOT/transfer.cpp" \
  host_impl.cpp "${STORAGE[@]}" font.cpp clock.cpp main_sdl.cpp \
  $(sdl2-config --libs)

echo "built: $HERE/tamapoke-emu"
