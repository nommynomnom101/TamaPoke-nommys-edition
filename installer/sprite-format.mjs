import UPNG from "upng-js";

export function requireArt(ok, message) { if (!ok) throw Error(message); }
const assert = requireArt;
const crcTable = Uint32Array.from({length:256}, (_, n) => {
  for (let b=0;b<8;b++) n=(n>>>1)^((n&1)?0xedb88320:0);
  return n>>>0;
});
export function crc32(bytes) {
  let value=0xffffffff;
  for (const b of bytes) value=crcTable[(value^b)&255]^(value>>>8);
  return ((value^0xffffffff)>>>0).toString(16).toUpperCase().padStart(8,"0");
}
export async function sha(bytes) {
  return Array.from(new Uint8Array(await crypto.subtle.digest("SHA-256",bytes)),
    b=>b.toString(16).padStart(2,"0")).join("");
}
const ascii = s => new TextEncoder().encode(s);
const u16 = n => [n&255,n>>>8];
export function join(parts) {
  const result=new Uint8Array(parts.reduce((n,p)=>n+p.length,0));
  let at=0; for (const p of parts) {result.set(p,at); at+=p.length;}
  return result;
}
function reader(bytes) {
  let at=0;
  const take=n=>{
    assert(Number.isSafeInteger(n)&&n>=0&&at+n<=bytes.length,"Truncated artwork.");
    const part=bytes.subarray(at,at+n);at+=n;return part;
  };
  return {take,byte:()=>take(1)[0],word:()=>{const a=take(2);return a[0]+256*a[1];},
    text:n=>new TextDecoder().decode(take(n)),end:()=>assert(at===bytes.length,"Unexpected trailing data.")};
}
function validPixels(data,colors) {
  assert(colors>0 && colors<=256 && data.every(x=>x===255 || x<colors),"Invalid sprite palette index.");
}
export function speciesFile(name) {
  const m=/^(p?s?)([0-9]{3})\.bin$/.exec(name);
  assert(m && +m[2]>=1 && +m[2]<=809,"Invalid artwork filename: "+name);
  return {dex:+m[2],shiny:m[1].includes("s"),pmd:m[1].includes("p")};
}
export function validate(name,bytes) {
  if(name==="thumbs.bin") return readThumbs(bytes);
  const {pmd}=speciesFile(name), r=reader(bytes);
  assert(bytes.length<=(pmd?3:4)*1048576 && r.text(4)===(pmd?"TPK2":"TPK1"),"Unexpected sprite format or size: "+name);
  if(!pmd) {
    const w=r.word(),h=r.word(),n=r.word(),ms=r.word(),colors=r.word();
    assert(w>0 && w<=256 && h>0 && h<=256 && n>0 && n<=64 && ms,"Invalid legacy animation.");
    r.take(colors*2);validPixels(r.take(w*h*n),colors);r.end();return;
  }
  const acts=r.byte(),colors=r.word(),pal=r.take(2*colors),seen=new Set();
  assert(acts>0 && acts<=12,"Invalid action count.");
  let thumb;
  for(let i=0;i<acts;i++) {
    const id=r.byte(),w=r.byte(),h=r.byte(),frames=r.byte();
    assert(id<12 && !seen.has(id) && w && h && frames && frames<=24,"Invalid sprite action.");
    seen.add(id);
    for(let frame=0;frame<frames;frame++) assert(r.word()>0,"Missing frame time.");
    const pixels=r.take(w*h*frames);
    validPixels(pixels,colors);
    if(id===0) thumb=thumbnail(w,h,pal,pixels);
  }
  r.end();assert(thumb,"Sprite has no Idle frame.");return thumb;
}
function thumbnail(w,h,pal,pixels) {
  const scale=Math.min(1,40/w,40/h), width=Math.max(1,Math.round(w*scale)),height=Math.max(1,Math.round(h*scale));
  const indices=[],colors=[],used=new Map();
  for(let y=0;y<height;y++) for(let x=0;x<width;x++){
    const old=pixels[Math.min(h-1,Math.floor(y/scale))*w+Math.min(w-1,Math.floor(x/scale))];
    if(old===255){indices.push(255);continue;}
    if(!used.has(old)){used.set(old,used.size);colors.push(pal[2*old],pal[2*old+1]);}
    indices.push(used.get(old));
  }
  assert(used.size,"Idle frame is transparent.");
  return join([[width,height,used.size],colors,indices]);
}
export function readThumbs(bytes) {
  assert(bytes.length>=6 && bytes.length<=4*1048576,"Invalid thumbnail file size.");
  const r=reader(bytes), map=new Map();
  assert(r.text(4)==="TPTH","Invalid thumbnail header.");
  const n=r.word(), table=r.take(4*n);
  assert(n<=809,"Unsupported thumbnail count.");
  const view=new DataView(table.buffer,table.byteOffset,table.byteLength);
  for(let i=0;i<n;i++) {
    const offset=view.getUint32(4*i,true);
    if(!offset) continue;
    assert(offset>=6+4*n && offset+3<=bytes.length,"Invalid thumbnail offset.");
    const [w,h,p]=bytes.subarray(offset,offset+3);
    if(!w && !h && !p) continue;
    assert(w>0 && h>0 && p>0 && w<=40 && h<=40,"Invalid thumbnail dimensions.");
    const end=offset+3+2*p+w*h;
    assert(end<=bytes.length,"Truncated thumbnail.");
    validPixels(bytes.subarray(offset+3+2*p,end),p);
    map.set(i+1,bytes.subarray(offset,end));
  }
  return map;
}
export function packThumbs(map) {
  const header=new Uint8Array(6+4*809), view=new DataView(header.buffer);
  header.set(ascii("TPTH"));view.setUint16(4,809,true);
  let at=header.length;const chunks=[header];
  for(let dex=1;dex<=809;dex++) if(map.has(dex)) {
    const entry=map.get(dex);
    view.setUint32(6+4*(dex-1),at,true);chunks.push(entry);at+=entry.length;
  }
  return join(chunks);
}
export const filename = r => "p"+(r.shiny?"s":"")+String(r.dex).padStart(3,"0")+".bin";
export async function download(url,hash,size) {
  let response;
  try { response=await fetch(url,{signal:AbortSignal.timeout(60000),credentials:"omit"}); }
  catch {throw Error("Download interrupted. Check the network and retry.");}
  assert(response.ok,"Download returned HTTP "+response.status);
  const bytes=new Uint8Array(await response.arrayBuffer());
  assert((size===undefined||bytes.length===size)&&await sha(bytes)===hash,"Artwork integrity check failed.");
  return bytes;
}
export async function convert(record,rev) {
  let cache;
  try{cache=await caches.open("tamapoke-art-v1");}catch{/* Storage can be disabled in private browsing. */}
  const key=new URL("./sprite-cache/"+record.sha256,location.href).href;
  const hit=await cache?.match(key);
  if(hit){const bytes=new Uint8Array(await hit.arrayBuffer());if(await sha(bytes)===record.sha256)return bytes;}
  const sheets=new Map(),colors=[],palette=new Map(),actions=[];
  for(const [id,name,row,w,h,times] of record.actions) {
    if(!sheets.has(name)) {
      const [size,hash]=record.sources[name];
      assert(/^[\w-]+$/.test(name) && /^\d{4}(\/\d{4})*$/.test(record.folder),"Invalid sheet path.");
      const url="https://raw.githubusercontent.com/PMDCollab/SpriteCollab/"+rev+"/sprite/"+record.folder+"/"+name+"-Anim.png";
      const bytes=await download(url,hash,size);
      const image=UPNG.decode(bytes.buffer);
      sheets.set(name,{width:image.width,height:image.height,pixels:new Uint8Array(UPNG.toRGBA8(image)[0])});
    }
    const sheet=sheets.get(name), data=new Uint8Array(w*h*times.length);
    assert(times.length<=24 && w*times.length<=sheet.width && (row+1)*h<=sheet.height,"Source dimensions differ.");
    let at=0;
    for(let f=0;f<times.length;f++) for(let y=0;y<h;y++) for(let x=0;x<w;x++) {
      const p=((row*h+y)*sheet.width+f*w+x)*4, rgba=sheet.pixels;
      if(rgba[p+3]<128){data[at++]=255;continue;}
      const color=(rgba[p]>>3)<<11|(rgba[p+1]>>2)<<5|rgba[p+2]>>3;
      if(!palette.has(color)){palette.set(color,palette.size);colors.push(...u16(color));}
      data[at++]=palette.get(color);
    }
    actions.push([id,w,h,times.length],times.flatMap(u16),data);
  }
  const bytes=join([ascii("TPK2"),[record.actions.length,...u16(palette.size)],colors,...actions]);
  assert(bytes.length===record.size && await sha(bytes)===record.sha256 && crc32(bytes)===record.crc,"Converted sprite hash mismatch.");
  validate(filename(record),bytes);
  try{await cache?.put(key,new Response(bytes));}catch{/* Storage quota does not affect transfer. */}
  return bytes;
}
