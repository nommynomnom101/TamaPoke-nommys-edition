# Sprites and built-in visual fallbacks

The source includes original geometric avatar, badge, background and starter placeholders plus generated tone tracks. It builds and runs Hybrid without an external sprite pack. On a writable FAT32 card, every named region remains available for normal play. When a sprite is absent, the renderer uses its built-in geometry or a name or dex-number fallback, depending on the screen. Explore can use the ordinary encounter pool in a region without a complete pack. With a detected compatible pack, Explore still prefers encounters with artwork.

## Install compatible optional art

1. Use a pack you have permission to use. The distribution includes no third-party sprite files and has no asset download step.
2. Power the board down and mount the microSD card on a computer. Copy compatible files into the `mons` folder at the root. Keep the existing `collection` directory and unrelated files intact.
3. For TPK2 animation, use `p001.bin` for normal dex 1 and `ps001.bin` for its optional shiny variant, continuing with the three-digit dex number. The normal sprite is used if the shiny file is missing. Optional `thumbs.bin` uses the indexed TPTH format. A legacy TPK1 file such as `001.bin` can supply the device's secondary sprite fallback. Renaming a PNG or ZIP does not convert its format.
4. Safely eject the card, reinsert it and start the board. If a sprite fails to load, verify the file format, dex number and folder. A partial or missing pack still permits play and does not require reinitializing saves.

For developers, `python tools/generate_preview_assets.py --check` verifies the embedded original assets. `python tools/generate_preview_assets.py --fixtures build/synthetic-mons` produces abstract TPK2 patterns for testing. Use them as fixtures and keep them with local build outputs. Authentic sprite fidelity and real-card installation await physical testing.
