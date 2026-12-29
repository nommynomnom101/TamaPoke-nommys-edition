// Exact Standard app identities. Never trust a version string found in flash.
// Both entries use the Farm Standard checkpoint and Collection namespace.
const released = [
  [2004000, "ad46616e3195e74f10a5322978c7e4748959dedf0dd271834f45d6eeb418b7d5"],
  [2328816, "64b5dcb10f59996b4e8bb6af0287e70e2c23828ec109cb230fea1a2ff064e906"]
];
const same = (a,b) => a.length === b.length && a.every((v,i) => v === b[i]);
const rounded = n => Math.ceil(n/4096)*4096;

async function read(loader, address, length, progress) {
  const out = new Uint8Array(length);
  for (let offset=0; offset<length; offset+=131072) {
    const n = Math.min(length-offset,131072);
    // The pinned esptool-js acknowledges SLIP packets but leaves the final
    // 16-byte stub digest in the transport. Compare the actual data below.
    const bytes = await loader.readFlash(address+offset,n);
    const trailer = await loader.transport.read(loader.FLASH_READ_TIMEOUT);
    if (bytes.length !== n || !(trailer instanceof Uint8Array) || trailer.length !== 16)
      throw Error("Incomplete flash read. Stop and check the connection.");
    out.set(bytes,offset);
    if (progress) progress(Math.floor(100*(offset+n)/length));
  }
  return out;
}

export async function compatible(loader, files, progress) {
  const app = files[3];
  if (app.address !== 0x10000 || !app.data.length || rounded(app.data.length)>0x300000)
    throw Error("Application would exceed app0.");
  // The exact two-sector initializer selects a valid app0, sequence 1.
  // Reject even otherwise valid OTA layouts and app1 rather than infer boot intent.
  for (let i=0;i<3;i++) {
    const {address,data} = files[i];
    if (!same(await read(loader,address,data.length),data))
      throw Error(["Unknown bootloader.","Incompatible partitions.","Unknown OTA state or active slot."][i]);
  }
  const size = Math.max(app.data.length,...released.map(([n])=>n));
  const installed = await read(loader,app.address,rounded(size),
    p=>progress("Checking installed Standard application",p));
  if (same(installed.subarray(0,app.data.length),app.data)) return;
  for (const [n,expected] of released) {
    const hash = await crypto.subtle.digest("SHA-256",installed.subarray(0,n));
    if (Array.from(new Uint8Array(hash),v=>v.toString(16).padStart(2,"0")).join("") === expected) return;
  }
  throw Error("Unrecognized Standard application. Personal, damaged and unknown installations cannot be updated here.");
}

export async function readback(loader,app,progress) {
  const bytes = await read(loader,app.address,rounded(app.data.length),
    p=>progress("Reading back application sectors",p));
  if (!same(bytes.subarray(0,app.data.length),app.data) ||
      !bytes.subarray(app.data.length).every(b=>b===255)) throw Error("Application sector readback mismatch.");
}
