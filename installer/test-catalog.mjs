// Run from the repository root after npm ci in build/ and a pinned local source checkout.
import {readFile} from "node:fs/promises";
import {resolve} from "node:path";
import {pathToFileURL} from "node:url";
import {createRequire} from "node:module";
import assert from "node:assert/strict";

const require=createRequire(import.meta.url);
const {buildSync}=require("../build/node_modules/esbuild");
buildSync({entryPoints:["installer/sprite-format.mjs"],bundle:true,format:"esm",
  platform:"browser",outfile:"build/test-format.mjs",nodePaths:["build/node_modules"]});
const {convert,filename,validate,packThumbs,readThumbs,sha}=await import(pathToFileURL(resolve("build/test-format.mjs")));
const json=async path=>JSON.parse(await readFile(path,"utf8"));
const index=await json("installer/catalog/index.json");
const folder=resolve(process.argv[2]||"build/collab","sprite");
globalThis.location=new URL("https://example.invalid/installer/");
const prefix="https://raw.githubusercontent.com/PMDCollab/SpriteCollab/"+index.revision+"/sprite/";
globalThis.fetch=async url=>{
  assert.ok(url.startsWith(prefix));
  const path=url.slice(prefix.length);
  assert.match(path,/^\d{4}(\/\d{4})*\/[\w-]+-Anim\.png$/);
  return new Response(await readFile(resolve(folder,path)));
};
const icons=new Map();
let count=0, bytes=0;
for(const region of index.regions){
  const path="installer/catalog/"+region.file;
  assert.equal(await sha(await readFile(path)),region.hash);
  const rows=await json(path);
  for(const record of rows){
    const name=filename(record);
    try{
      const data=await convert(record,index.revision);
      bytes+=data.length;
      const thumbnail=validate(name,data);
      if(!record.shiny)icons.set(record.dex,thumbnail);
      count++;
    }catch(error){throw Error(name+" in "+region.region+": "+error.message);}
  }
  console.log("PASS",region.region,rows.length);
}
assert.equal(readThumbs(packThumbs(icons)).size,icons.size);
console.log("Verified",count,"animations,",icons.size,"thumbnails and",bytes,"packed bytes.");
