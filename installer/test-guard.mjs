import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {createHash} from "node:crypto";
import {preflight} from "./guard.mjs";

const {images} = JSON.parse(readFileSync("build/site/build.json"));
const options = {
  fileArray: images.map(p => ({address:p.offset, data:readFileSync("build/site/"+p.path)})),
  eraseAll:false, compress:true, flashMode:"keep", flashFreq:"keep", flashSize:"keep",
};
const loader = {
  chip:{CHIP_NAME:"ESP32-S3"}, IS_STUB:true, detectFlashSize:async () => "16MB",
  flashMd5sum:async (off, len) => {
    assert.equal(off, 0);
    assert.equal(len, 16777216);
    return createHash("md5").update(Buffer.alloc(len, 255)).digest("hex");
  }
};
await preflight(loader, options, images);
for (const change of [{IS_STUB:false}, {chip:{CHIP_NAME:"ESP32"}},
    {detectFlashSize:()=>"8MB"}, {flashMd5sum:()=>"occupied"},
    {flashMd5sum:()=>{throw Error("read failed")}}]) {
  await assert.rejects(preflight({...loader,...change}, options, images));
}
for (const change of [{eraseAll:true}, {flashMode:"dio"}, {fileArray:[]}]) {
  await assert.rejects(preflight(loader, {...options,...change}, images));
}
const app = options.fileArray[3];
app.address++;
await assert.rejects(preflight(loader, options, images));
app.address--;
app.data[0] ^= 1;
await assert.rejects(preflight(loader, options, images));
