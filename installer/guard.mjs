// Release hashes are anchored in the same HTML that pins the JS bundle by SRI.
const layout = [
  ["TamaPoke.ino.bootloader.bin", 0, 0x8000],
  ["TamaPoke.ino.partitions.bin", 0x8000, 3072],
  ["boot_app0.bin", 0xe000, 8192],
  ["TamaPoke.ino.bin", 0x10000, 0x300000],
];
export const names = ["bootloader", "partition table", "OTA boot selection", "Hybrid game"];

async function verifiedFile(path, hash) {
  const response = await fetch(path, {
    redirect: "error", cache: "no-store", signal: AbortSignal.timeout(90000)
  });
  if (!response.ok) throw Error(path + " returned HTTP " + response.status);
  const bytes = new Uint8Array(await response.arrayBuffer());
  const digest = new Uint8Array(await crypto.subtle.digest("SHA-256", bytes));
  const hex = Array.from(digest, b => b.toString(16).padStart(2,"0")).join("");
  if (hex !== hash) throw Error("SHA-256 mismatch for " + path + ". Reload the page.");
  return bytes;
}

export async function release(progress) {
  const record = document.querySelector("#install").dataset;
  const json = async (path, hash) =>
    JSON.parse(new TextDecoder().decode(await verifiedFile(path, hash)));
  const manifest = await json("manifest.json", record.manifest);
  const build = await json("build.json", record.build);
  const [target] = manifest.builds;
  if (manifest.name !== "TamaPoke nommys edition" || build.mode !== "Hybrid" ||
      record.revision !== build.revision || record.version !== build.version ||
      manifest.version !== build.version + "+" + build.revision ||
      manifest.new_install_prompt_erase !== true || manifest.new_install_improv_wait_time !== 0 ||
      manifest.builds.length !== 1 || target.chipFamily !== "ESP32-S3" ||
      target.parts.length !== 4 || build.images.length !== 4) throw Error("Release mismatch.");
  const files = [];
  for (const [i, part] of target.parts.entries()) {
    const [name, address, limit] = layout[i];
    const ref = build.images[i];
    if (!/^[a-f0-9]{64}$/.test(ref.sha256) || !/^[a-f0-9]{32}$/.test(ref.md5) ||
        part.path !== ref.path || part.path !== ref.sha256.slice(0,16) + "-" + name ||
        part.offset !== ref.offset || part.offset !== address ||
        !(ref.size > 0 && ref.size <= limit && ref.size % 4 === 0)) {
      throw Error("Invalid image layout.");
    }
    progress("Downloading and checking " + names[i] + " (" + (i+1) + "/4)");
    const data = await verifiedFile(part.path, ref.sha256);
    if (data.length !== ref.size) throw Error("Unexpected image size.");
    files.push({address, data, md5: ref.md5});
  }
  return files;
}
