#!/bin/bash
# Headless tests. They compile the REAL firmware sources against the emulator's
# hardware stubs, so they assert against Pet/Party/Combatant themselves rather
# than restating their rules -- a harness that re-implements a formula only
# proves the transcription.
#
#   bash tools/emu/tests/run.sh          # everything
#   bash tools/emu/tests/run.sh battle   # just the ones matching "battle"
#
# Two of these exist because nothing else can catch what they catch:
#   flush_test  -- a screen that never calls gfx->flush() leaves the panel
#                  frozen, and headless screenshots CANNOT see it: --shot reads
#                  gfx->buffer() straight out and never consults frameReady.
#                  The training submenu shipped frozen exactly this way.
#   i18n_test   -- STRINGS is positional; a short language row is zero-padded by
#                  the compiler with no diagnostic, silently shifting every
#                  string after the gap in that language only.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
EMU="$(cd "$HERE/.." && pwd)"
ROOT="$(cd "$EMU/../.." && pwd)"
FILTER="${1:-}"
BOOT="${TAMAPOKE_AUTHORITY_BOOT:-0}"
GAMEPLAY="${TAMAPOKE_AUTHORITY_GAMEPLAY:-0}"

command -v sdl2-config >/dev/null || { echo "SDL2 not found (brew install sdl2)" >&2; exit 1; }

# sketch.cpp + proto.h come from the normal build; this also proves the emulator
# still compiles before anything is tested against it
OUT="$(mktemp -d)"
OUT_FW="$OUT/firmware.log"
trap 'rm -rf "$OUT"' EXIT

bash "$EMU/build.sh" >/dev/null

# The emulator generates proto.h with every prototype at the top, so it will
# happily compile a sketch that arduino-cli rejects for using a function before
# it is declared. That shipped once. If arduino-cli is installed, the firmware
# build is the one that decides.
if command -v arduino-cli >/dev/null; then
  FQBN="esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB"
  FW_CPP_FLAGS="-DTAMAPOKE_AUTHORITY_BOOT=$BOOT"
  if [ "$GAMEPLAY" = 1 ]; then
    FW_CPP_FLAGS+=' -DTAMAPOKE_AUTHORITY_GAMEPLAY=1 -DTAMAPOKE_ESP32_HYBRID_WRITES=1'
  fi
  FW_FLAGS=(--build-property "compiler.cpp.extra_flags=$FW_CPP_FLAGS")
  if [ "$BOOT" = 1 ]; then
    FW_LINK_FLAGS='-Wl,--wrap=esp_partition_write,--wrap=esp_partition_write_raw,--wrap=esp_partition_erase_range'
    if [ "$GAMEPLAY" != 1 ]; then FW_LINK_FLAGS+=',-u,tamapoke_gameplay_save_link'; fi
    FW_FLAGS+=(--build-property "compiler.c.elf.extra_flags=$FW_LINK_FLAGS")
  fi
  if ! arduino-cli compile --fqbn "$FQBN" "${FW_FLAGS[@]}" "$ROOT" >/dev/null 2>"$OUT_FW"; then
    echo "=== THE FIRMWARE DOES NOT COMPILE (the emulator does; that is not the same thing)"
    grep -i error "$OUT_FW" | head -5
    exit 1
  fi
fi

# arrays, not a string: the sprite dir has to reach the compiler still quoted,
# and passing these through eval silently strips them
CORE=("$ROOT/gbsynth.cpp" "$ROOT/pet.cpp" "$ROOT/i18n.cpp" "$ROOT/party.cpp" "$ROOT/battle.cpp" "$ROOT/link.cpp" "$ROOT/save.cpp" "$ROOT/wild.cpp" "$ROOT/collection_codec.cpp" "$ROOT/collection_migration_codec.cpp" "$ROOT/transfer.cpp" "$ROOT/pokemon_snapshot_codec.cpp" "$ROOT/pet_snapshot.cpp" "$ROOT/pokemon_checkpoint.cpp" "$ROOT/checkpoint_wire.cpp" "$ROOT/player_checkpoint.cpp" "$ROOT/save_authority.cpp" "$ROOT/legacy_save.cpp" "$ROOT/save_clock.cpp")
FLAGS=(-std=c++17 -O1 -w -I"$EMU" -I"$ROOT" -DTAMAPOKE_AUTHORITY_BOOT="$BOOT" -DTAMAPOKE_AUTHORITY_GAMEPLAY="$GAMEPLAY" -DSPRITE_DIR="\"$ROOT/tools/sdcard/mons\"")

# these drive setup()/loop()/render(), so they need the sketch itself
needs_sketch() { case "$1" in gameplay_save_test|boot_test|touch_test|flush_test|joy_test|anim_test|swipe_test|lan_test|console_test|hit_test|starter_test|release_test) return 0;; *) return 1;; esac; }

# sprite_test drives PmdMon straight off the sprite directory, so it needs the
# host's SD stubs but none of the sketch
needs_host() { case "$1" in sprite_test) return 0;; *) return 1;; esac; }

pass=0; fail=0
for src in "$HERE"/*_test.cpp; do
  name="$(basename "$src" .cpp)"
  [ -n "$FILTER" ] && [[ "$name" != *"$FILTER"* ]] && continue
  # The preview loop intentionally bypasses every legacy gameplay entry point.
  if [ "$GAMEPLAY" = 1 ]; then
    { [ "$name" = gameplay_save_test ] || [ "$name" = power_policy_test ] || [ "$name" = art_upload_test ]; } || continue
  else
    [ "$name" != gameplay_save_test ] && [ "$name" != art_upload_test ] || continue
    if [ "$BOOT" = 1 ] && [ "$name" != boot_test ] && needs_sketch "$name"; then continue; fi
  fi
  extra=()
  needs_sketch "$name" && extra=("$EMU/sketch.cpp" "$EMU/host_impl.cpp" "$EMU/font.cpp" "$EMU/clock.cpp")
  needs_host "$name" && extra=("$EMU/host_impl.cpp" "$EMU/font.cpp")
  srcs=("${CORE[@]}")
  case "$name" in
    boot_test|collection_sd_test) srcs+=("$ROOT/collection.cpp" "$ROOT/collection_migration.cpp" "$ROOT/save_ownership.cpp"); extra+=(-I"$HERE/sim_sd");;
    gameplay_save_test)
      srcs+=("$ROOT"/{boot_authority,gameplay_save,collection,collection_migration,save_ownership,ownership,pedometer}.cpp)
      extra=("$EMU/sketch.cpp" "$EMU/host_impl.cpp" "$EMU/font.cpp");;
    recovery_test|ownership_test) srcs+=("$ROOT"/{collection,collection_migration,save_ownership,ownership}.cpp); extra+=(-I"$HERE/sim_sd" -DTAMAPOKE_HOST_RECOVERY=1);;
    transfer_test) ;; # supplies its own SD stub for transaction fault injection
    synth_test) srcs=("$ROOT/gbsynth.cpp");;
    sd_backup_test|power_policy_test|art_upload_test) srcs=();;
    *) srcs+=("$EMU/collection_stub.cpp");;
  esac
  if [ "$BOOT" = 1 ]; then
    extra+=(-I"$HERE/sim_sd")
    if [ "$name" = boot_test ]; then srcs+=("$ROOT/boot_authority.cpp"); fi
  fi
  # every test starts from a clean NVS so one cannot leak state into the next
  rm -f "$OUT/tamapoke.nvs"
  if ! g++ "${FLAGS[@]}" -o "$OUT/$name" "$src" "${srcs[@]}" "${extra[@]}" 2>"$OUT/$name.log"; then
    echo "=== $name: DID NOT COMPILE"; tail -5 "$OUT/$name.log"; fail=$((fail+1)); continue
  fi
  echo "=== $name"
  # pipefail matters: piping the test through grep would otherwise report
  # grep's exit status and every failure would be counted as a pass
  if (cd "$OUT" && set -o pipefail && "./$name" 2>&1 | grep -vE '^(TamaPoke fw|emu:|RTC )'); then
    pass=$((pass+1))
  else
    echo "    ^ $name FAILED"
    fail=$((fail+1))
  fi
done

echo
echo "suites passed: $pass, failed: $fail"
[ "$fail" -eq 0 ]
