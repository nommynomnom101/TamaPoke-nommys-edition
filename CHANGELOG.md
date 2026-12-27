# Changelog

## 3.12-farm-rc.1 · local validation candidate

- Added six animated berry plots, Box helpers, free seeds, elapsed growth and a basket for feeding or Mart wallet sales.
- Added transactional Farm storage and guarded forward upgrades. [Controls and rollback requirements](docs/FARM.md).
- Public installer and published artifacts remain unchanged.

## 3.12-community-rc.5 — gameplay bug-fix candidate

- Synchronize the live Pokémon's local combat level and base stats when time progression crosses a level during battle. Preserve HP damage, ailments and stat stages, identify gym normalization on the battle display, and improve home-level text contrast and fit.
- Rebalance capture odds by the existing species rarity tiers and remaining HP, with ball and status modifiers. Only Master Balls intentionally guarantee a valid capture.
- Settle wild victories at 10 + twice the opponent level and gym victories at 100 + five times the final opponent level, subject to the wallet cap. EXP, gym training, badges and Explore loot commit with the money. Capture, fleeing, defeat and LAN matches award no money.
- Remove the direct Gym Battle menu row. The existing right swipe still opens the regional chooser.
- Retry failed verified-save admission in place with bounded delays and a manual Retry Now control. Remove the destructive reset option from recovery.
- Show training progress against the unlocked prestige allowance, including saved training above earlier caps.
- Page through all eligible Party combatants, including the sixth banked slot in local wild fights. Roll Explore species independently of optional artwork.
- Preserve the consolidated RC4 storage and installer improvements. RC5 wallet validation reads prior saves without a schema change. Use a paired pre-update backup if returning to RC4 after gameplay.
- Physical hardware validation is deferred.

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
