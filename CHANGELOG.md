# Changelog

## 3.12-community-rc.3

Replaced the 12 embedded battle backgrounds with original retro pixel-art day/night scenes. Meadow, beach, forest, volcano, mountain and snow each have matching day and night artwork. Pokémon sprite downloads remain separate and optional. No gameplay or storage mechanics were intentionally changed.

## 3.12-community-rc.1 — TamaPoke nommys edition source publication

- Make regional selection and Explore available in Hybrid with no optional
  sprite files. Preserve installed-art encounters and the Collection checks.
- Exercise a battle, capture and recovery on an empty-art card in the Hybrid
  regression. Document optional art installation and physical acceptance.

## 3.12-public-preview.2 — 2026-11-24 (unpublished)

- Verify first-start consent after Personal reset and check subsequent automatic boots.
- Check SD thumbnail bounds and animation timing. Correct fixed-damage immunity,
  AI score comparison, and saturation of rally and care counters.
- Add Personal mode to native CI and give each build mode a distinct version string.
- Document the traced MIT fork point, pinned offline game-data inputs, remaining
  rights decision and upstream integration review.

## 3.12-public-preview.1 — 2026-11-23 (unpublished)

- Export stabilization-5 into independent history, excluding private development data.
- Replace avatars, backgrounds, badge art and extracted music with original preview assets.
- Replace downloaded sprite-test dependency with synthetic TPK2 fixtures.
- Default compile helper to Hybrid and identify all build variants as previews.
- Exclude stale installers/binaries, old screenshots, caches and hardware-writing utilities.
- Add release documentation, privacy checks and native CI.

Inherited stabilization-5 includes touch elapsed-time handling, wake/input/power
regressions, hybrid collection/checkpoint ownership and recovery integration.
No save schema or gameplay algorithm was changed by this packaging pass.
