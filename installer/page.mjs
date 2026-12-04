import "./esp/install-button.js";

// The installer lives in an inert <template>. There is no public activation switch.
const byId = id => document.getElementById(id);
byId("serial").textContent = (isSecureContext && "serial" in navigator
  ? "Web Serial is available in this browser."
  : "Web Serial is unavailable here. Use desktop Chrome or Edge over HTTPS.")
  + " Browser support does not confirm board compatibility.";

function reveal() {
  if (location.hash === "#backup") byId("backup").open = true;
}
window.addEventListener("hashchange", reveal);
document.querySelector('a[href="#backup"]').onclick = () => byId("backup").open = true;
reveal();

async function download(path) {
  const response = await fetch(path, { cache: "no-store" });
  if (!response.ok) throw Error(path);
  return response;
}
const verify = byId("verify");
verify.hidden = false;
verify.onclick = async () => {
  const result = byId("result");
  verify.disabled = true;
  result.textContent = "Checking the manifest and four files…";
  try {
    const build = await (await download("build.json")).json();
    const manifest = await (await download("manifest.json")).json();
    const revision = document.querySelector(".version a").href.split("/").pop();
    const [target] = manifest.builds;
    if (revision !== build.revision || manifest.version !== build.version + "+" + revision ||
        manifest.builds.length !== 1 || target.chipFamily !== "ESP32-S3" ||
        target.parts.length !== 4 || build.images.length !== 4) throw Error("Build mismatch");
    for (const [i, part] of target.parts.entries()) {
      const ref = build.images[i];
      if (!/^[a-f0-9]{16}-[\w.]+\.bin$/.test(part.path) ||
          part.path !== ref.path || part.offset !== ref.offset) throw Error("Layout mismatch");
      const buffer = await (await download(part.path)).arrayBuffer();
      const hash = new Uint8Array(await crypto.subtle.digest("SHA-256", buffer));
      const hex = Array.from(hash, b => b.toString(16).padStart(2, "0")).join("");
      if (buffer.byteLength !== ref.size || hex !== ref.sha256) throw Error("File mismatch");
    }
    result.textContent = "All four sizes and SHA-256 hashes match this build. Hardware acceptance is still pending.";
  } catch {
    result.textContent = "Verification failed. Do not use these files. Reload and retry or report the issue on GitHub.";
  } finally {
    verify.disabled = false;
  }
};
