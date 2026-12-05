import { EwtInstallDialog } from "esp-web-tools/dist/install-dialog.js";
import { ESPLoader, Transport } from "esptool-js";
import { html } from "lit";
import { names, release } from "./guard.mjs";

const byId = id => document.getElementById(id);
const install = byId("install");
const status = byId("serial");

// Preserve esptool's SLIP framing but release the writer even on USB failure.
// Otherwise disconnect() can wait forever on the lock after a rejected write.
class SerialTransport extends Transport {
  async write(data) {
    if (!this.device.writable || this.lost) throw Error("USB connection lost.");
    const writer = this.device.writable.getWriter();
    try {
      await writer.write(this.slipWriter(data));
    } finally {
      writer.releaseLock();
    }
  }
}

// Extend the pinned ESP Web Tools dialog. Keep its modal, progress, cancel
// handling and wake lock. Never enter the stock Improv/reset/flash flows.
class TamaInstallDialog extends EwtInstallDialog {
  constructor() {
    super();
    this._state = "INSTALL";
    this.stage = "busy";
    this.message = "Connecting to the board";
    this.onDisconnect = () => {
      this.transport.lost = true;
      if (this.stage === "choice" || this.stage === "erase") this.fail(Error("USB connection lost."));
    };
  }

  async _initialize() {
    try {
      this.transport = new SerialTransport(this.port);
      this.port.addEventListener("disconnect", this.onDisconnect);
      const loader = this.loader = new ESPLoader({ transport: this.transport, baudrate: 115200 });
      await loader.detectChip();
      if (loader.chip.CHIP_NAME !== "ESP32-S3") throw Error("Wrong chip. ESP32-S3 required.");
      const info = await loader.getSecurityInfo();
      if (info.chipId !== 9 || info.parsedFlags.SECURE_BOOT_EN ||
          info.parsedFlags.SECURE_DOWNLOAD_ENABLE || info.flashCryptCnt !== 0) {
        throw Error("Protected or unidentified device. Installation refused.");
      }
      await loader.chip.postConnect(loader);
      await loader.runStub();
      if (!loader.IS_STUB) throw Error("Could not start the verification tool in RAM.");
      await this.checkFlash();
      this.show("choice");
    } catch (e) {
      await this.fail(e);
    }
  }

  async checkFlash() {
    if (this.transport.lost || !this.port.readable) throw Error("USB connection lost.");
    if (await this.loader.detectFlashSize() !== "16MB") throw Error("Expected 16 MB of flash.");
  }

  show(stage, message, percent) {
    this.stage = stage;
    this.message = message;
    this.percent = percent;
    this.requestUpdate();
  }

  async disconnect() {
    this.port.removeEventListener("disconnect", this.onDisconnect);
    if (this.port.readable || this.port.writable) {
      try {
        await this.transport.disconnect();
      } catch {
        status.textContent = "Could not close the port. Disconnect the cable before reconnecting.";
      }
    }
  }

  _closeDialog() {
    if (this.stage === "busy" || this.stage === "closing") return;
    this.stage = "closing";
    super._closeDialog();
  }

  async _handleClose() {
    await this.disconnect();
    await super._handleClose();
  }

  async fail(error) {
    const msg = (this.message || "Connection") + " — " + (error.message || error);
    this.show("busy", "Closing connection");
    await this.disconnect();
    this.show("failed", msg);
  }

  choose() {
    if (this.stage !== "choice" || !this.shadowRoot.querySelector("#risk").checked) return;
    if (this.shadowRoot.querySelector("#erase").checked) this.show("erase");
    else this.run(false);
  }

  async run(erase) {
    if (erase === true) {
      if (this.stage !== "erase" || this.shadowRoot.querySelector("#phrase").value !== "ERASE") return;
    } else if (erase !== false || this.stage !== "choice" ||
        !this.shadowRoot.querySelector("#risk").checked || this.shadowRoot.querySelector("#erase").checked) return;
    const progress = (label, pct) => this.show("busy", label, pct);
    progress("Checking release");
    this._wakeLock.acquire();
    try {
      // Validate every download before either destructive operation.
      const files = await release(progress);
      progress("Checking connection");
      await this.checkFlash();
      this.started = true;
      if (erase) {
        progress("Erasing internal flash");
        await this.loader.eraseFlash();
      }
      progress("Writing firmware");
      await this.loader.writeFlash({
        fileArray: files, eraseAll: false, compress: true,
        flashSize: "keep", flashMode: "keep", flashFreq: "keep",
        reportProgress: (i, written, total) =>
          progress("Writing " + names[i] + " (" + (i+1) + "/4)", Math.floor(100 * written / total))
      });
      for (const [i, file] of files.entries()) {
        progress("Verifying " + names[i] + " on device");
        if (await this.loader.flashMd5sum(file.address, file.data.length) !== file.md5) {
          throw Error("Flash readback mismatch at 0x" + file.address.toString(16) + ".");
        }
      }
      await this.disconnect();
      this.show("done");
    } catch (e) {
      await this.fail(e);
    } finally {
      this._wakeLock.release();
    }
  }

  _renderInstall() {
    const build = install.dataset.version + " · " + install.dataset.revision.slice(0, 10);
    const close = html`<button @click=${this._closeDialog}>Close</button>`;
    const panel = (title, body, actions = close) => [title, html`
      <style>
        .copy { line-height:1.45; overflow-wrap:anywhere }
        .copy p { margin:.65em 0 }
        .copy label { display:block; margin:1em 0; cursor:pointer }
        input { accent-color:#096659; font:inherit }
        button { border:none; border-radius:1em; padding:.7em 1em; font:600 1em system-ui; cursor:pointer }
        .next { background:#096659; color:white }
        .danger { background:#a43318; color:white }
        button:disabled { background:#e0e5e4; color:#53615e; cursor:not-allowed }
      </style>
      <div class="copy" slot="content">${body}</div>
      <div slot="actions">${actions}</div>`];
    if (this.stage === "choice") return panel("Install TamaPoke nommys edition", html`
      <b>ESP32-S3 · 16 MB detected</b><p>Hybrid ${build} · untested on hardware.</p>
      <p>By default, only the four firmware regions are rewritten, including the partition
      table and OTA boot selection. Factory firmware will be overwritten.
      <b>Either choice can destroy your Pokémon and progress.</b></p>
      <label><input id="risk" type="checkbox" @change=${e => {
        this.shadowRoot.querySelector("#next").disabled = !e.target.checked;
      }}> I checked my Waveshare ESP32-S3-Touch-AMOLED-1.75 (8 MB OPI PSRAM) and accept possible data loss.</label>
      <label><input id="erase" type="checkbox" @change=${e => {
        this.shadowRoot.querySelector("#next").textContent = e.target.checked ? "Review erase" : "Install without full erase";
      }}> <b>Erase all internal flash</b> (optional, permanent)</label>
      <p>The installer leaves the microSD alone. Erasing can break the link to your saved Collection.</p>`,
      html`${close}<button id="next" class="next" disabled @click=${this.choose}>Install without full erase</button>`);
    if (this.stage === "erase") return panel("Permanently erase this device?", html`
      <p>All 16 MB of internal flash, including player identity, saves and firmware, will be erased.
      This cannot be undone. The microSD is not formatted, but its Collection may become unusable.</p>
      <label>Type ERASE to confirm<br><input id="phrase" autocomplete="off" @input=${e => {
        this.shadowRoot.querySelector("#confirm").disabled = e.target.value !== "ERASE";
      }}></label>`, html`<button @click=${() => this.show("choice")}>Back</button>
        <button class="danger" id="confirm" disabled @click=${() => this.run(true)}>Erase and install</button>`);
    if (this.stage === "done") return panel("Installation verified", html`
      <p>All four flash regions match Hybrid ${build}. Gameplay has not been checked.</p>
      <p>Power off, insert a writable FAT32 microSD and power on without holding BOOT.
      If needed, tap RESET. Sprites are optional. For a new game use a spare card.
      If storage recovery blocks boot, stop and keep the board and card together.</p>`);
    if (this.stage === "failed") return panel("Installation failed", html`
      <b role="alert">${this.message}</b><p>Hybrid ${build}</p>
      <p>${this.started ? "Flash may be incomplete. Preserve the board and card and record this error." :
      "No firmware was written or erased. Check the cable, model and port. Close other serial apps."}</p>
      <p>To reconnect, close this dialog, hold BOOT, tap RESET, release BOOT and select the port again. Do not erase to fix a connection.</p>`);
    return ["TamaPoke installer", this._renderProgress(html`<span role="status">${this.message}</span>
      <p>Keep this tab open and the cable connected.</p>`, this.percent)];
  }
}
customElements.define("tama-install-dialog", TamaInstallDialog);

if (isSecureContext && typeof navigator.serial?.requestPort === "function" &&
    !/Android|TikTok/i.test(navigator.userAgent)) {
  install.disabled = false;
  status.textContent = "Select your USB port, then review the installation before writing.";
  install.onclick = async () => {
    install.disabled = true;
    status.textContent = "";
    try {
      const port = await navigator.serial.requestPort();
      const dialog = new TamaInstallDialog();
      dialog.port = port;
      dialog.addEventListener("closed", () => { install.disabled = false; install.focus(); }, {once:true});
      document.body.append(dialog);
    } catch (e) {
      status.textContent = e.name === "NotFoundError" ? "No port selected. Check your USB data cable and try again." :
        "Cannot select a port. " + e.message;
      install.disabled = false;
    }
  };
} else {
  status.textContent = "This browser cannot connect to your TamaPoke. Open this page in a supported Chrome or Edge browser on your computer.";
}

function reveal() {
  if (location.hash === "#backup") byId("backup").open = true;
}
window.addEventListener("hashchange", reveal);
document.querySelector('a[href="#backup"]').onclick = () => byId("backup").open = true;
reveal();

const verify = byId("verify");
verify.hidden = false;
verify.onclick = async () => {
  verify.disabled = true;
  const show = message => byId("result").textContent = message;
  try {
    await release(show);
    show("All four sizes and SHA-256 hashes match this build.");
  } catch (e) {
    show("Verification failed. " + e.message);
  } finally {
    verify.disabled = false;
  }
};
