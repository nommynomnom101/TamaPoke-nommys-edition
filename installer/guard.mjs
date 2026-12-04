// Called on the actual byte buffers passed to esptool-js, before any write.
export async function preflight(loader, options, images) {
  if (loader.chip.CHIP_NAME !== "ESP32-S3" || !loader.IS_STUB ||
      await loader.detectFlashSize() !== "16MB") {
    throw new Error("Expected an ESP32-S3 with 16 MB flash and a working RAM stub.");
  }
  if (options.eraseAll !== false || options.compress !== true ||
      ["flashSize", "flashFreq", "flashMode"].some(k => options[k] !== "keep") ||
      options.fileArray.length !== 4 || images.length !== 4) {
    throw new Error("Unexpected flash options or incomplete image set.");
  }
  for (const [i, { address, data }] of options.fileArray.entries()) {
    const ref = images[i];
    const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", data));
    const hex = Array.from(digest, b => b.toString(16).padStart(2, "0")).join("");
    if (address !== ref.offset || data.length !== ref.size || hex !== ref.sha256) {
      throw new Error("Image or address mismatch. No images written.");
    }
  }
  // MD5 is the stub's readback protocol. Expect 16 MiB of 0xff, including gaps.
  if (await loader.flashMd5sum(0, 0x1000000) !== "d5929b7a5ad99f511fc83d7d0b48b85f") {
    throw new Error("Flash is occupied or unreadable. Stop. Do not erase it.");
  }
}
