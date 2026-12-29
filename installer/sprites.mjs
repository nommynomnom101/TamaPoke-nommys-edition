import { zipSync, strToU8 } from "fflate";
import { GamePort } from "./sprite-serial.mjs";
import { convert, filename, validate, readThumbs, packThumbs, crc32, download, speciesFile, requireArt as check } from "./sprite-format.mjs";

import {validatePortraits} from "./portraits.mjs";
const el=id=>document.getElementById(id), flash=el("install");
const say=t=>el("art-status").textContent=t;
let index, game, busy=false, ownsPort=false;
let local=[], pack=null;
const pokemon=()=>el("art-mode").value!=="portraits";
const portraits=()=>el("art-mode").value!=="pokemon";
el("art-mode").onchange=()=>{
  el("portrait-fields").hidden=!portraits();
  el("pokemon-fields").hidden=el("sprite-options").hidden=!pokemon();
  el("portrait-replace").checked=false;
  progress("",0,1); buttons();
};
el("portrait-pack").onchange=async e=>{
  const file=e.target.files[0];
  pack=null; el("portrait-replace").checked=false;
  busy=true; buttons();
  try {
    check(file && file.size<=86032,"Choose a portrait library up to 86,032 bytes.");
    const data=new Uint8Array(await file.arrayBuffer());
    const count=validatePortraits(data);
    pack={data,crc:crc32(data),count};
    el("portrait-summary").textContent=count+" portraits · "+data.length+" bytes · CRC32 "+pack.crc;
  } catch(err) { e.target.value=""; el("portrait-summary").textContent=err.message; }
  finally { busy=false; buttons(); }
};
const supported=!!navigator.serial?.requestPort && isSecureContext && !/Android|TikTok/i.test(navigator.userAgent);
const mib=n=>(n/1048576).toFixed(2)+" MiB";
const json=b=>JSON.parse(new TextDecoder().decode(b));
const scope=()=>index.regions.filter(r=>el("region").value==="all" || r.region===el("region").value);
function buttons(){
  el("art-connect").disabled=!supported || busy || (!ownsPort && flash.disabled);
  el("art-connect").textContent=game?"Disconnect TamaPoke":"Connect TamaPoke";
  el("art-send").disabled=!game || busy || (pokemon() && !index) || (portraits() && !pack);
  el("clean").disabled=flash.disabled;
  for(const id of ["art-mode","portrait-pack","portrait-replace"])el(id).disabled=busy;
  const empty=local.length && index && !local.some(f=>scope().some(g=>f.dex>=g.lo && f.dex<=g.hi));
  el("art-send").disabled ||= pokemon() && !!empty;
  el("art-check").disabled=el("art-send").disabled;
  el("art-download").disabled=busy || !pokemon() || !index || !!empty || el("region").value==="all";
  el("region").disabled=el("local-art").disabled=busy;
}
new MutationObserver(buttons).observe(flash,{attributes:true,attributeFilter:["disabled"]});
function progress(name,qty,max){
  el("art-progress").max=max||1;el("art-progress").value=qty;
  el("art-file").textContent=name;
}
async function drop(){
  if(game)await game.close();
  game=null;el("portrait-replace").checked=false;if(ownsPort)flash.disabled=false;ownsPort=false;buttons();
}
el("art-connect").onclick=async()=>{
  if(game){await drop();say("Disconnected.");return;}
  if(flash.disabled || busy)return;
  busy=true;ownsPort=true;flash.disabled=true;buttons();
  try{
    const port=await navigator.serial.requestPort();
    game=new GamePort(port);say("Looking for TamaPoke in gameplay mode…");await game.open();
    say("Connected to the game. Choose artwork, then install.");
  }catch(e){await drop();say(e.name==="NotFoundError"?"No port selected. Connect a USB data cable and try again.":e.message);}
  finally{busy=false;buttons();}
};
async function records(region){
  if(local.length)return local.filter(r=>r.dex>=region.lo && r.dex<=region.hi);
  const rows=json(await download("catalog/"+region.file,region.hash));
  return rows.map(r=>({...r,name:filename(r),get:()=>convert(r,index.revision)}));
}
function refresh(){
  if(!index)return;
  const r=scope();
  const picked=local.filter(f=>r.some(g=>f.dex>=g.lo && f.dex<=g.hi));
  const normals=local.length?new Set(picked.filter(f=>!f.shiny).map(f=>f.dex)).size:r.reduce((n,g)=>n+g.normal,0);
  const shiny=local.length?new Set(picked.filter(f=>f.shiny).map(f=>f.dex)).size:r.reduce((n,g)=>n+g.shiny,0);
  const bytes=local.length?picked.reduce((n,g)=>n+g.size,0):r.reduce((n,g)=>n+g.bytes,0);
  el("art-coverage").textContent=normals+" normal · "+shiny+" shiny · "+mib(bytes)+(local.length?" selected files":" source download before caching");
  buttons();
}
el("region").onchange=()=>{refresh();progress("",0,1);};
let importedThumbs=new Map();
async function importLocal(files){
  const result=[],seen=new Set(),thumbs=new Map();
  async function add(name,blob){
    if(name==="thumbs.bin"){
      check(blob.size<=4194304,"Thumbnail file is too large.");
      for(const [dex,data] of readThumbs(new Uint8Array(await blob.arrayBuffer()))){
        if(thumbs.has(dex))check(crc32(thumbs.get(dex))===crc32(data),"Conflicting supplied thumbnails.");
        thumbs.set(dex,data);
      }
      return;
    }
    const meta=speciesFile(name);
    check(blob.size>0 && blob.size<=4194304 && !seen.has(name),"Duplicate or oversized file: "+name);
    seen.add(name);const get=async()=>new Uint8Array(await blob.arrayBuffer());
    const data=await get();validate(name,data);
    result.push({...meta,name,get,size:blob.size,crc:crc32(data),credits:[]});
  }
  for(const file of files){
    if(!file.name.toLowerCase().endsWith(".pak")){await add(file.name,file);continue;}
    const head=new Uint8Array(await file.slice(0,100000).arrayBuffer());
    const view=new DataView(head.buffer), decoder=new TextDecoder();
    check(decoder.decode(head.slice(0,4))==="TPAK","Invalid region pack.");
    const count=view.getUint16(4,true);check(count>0 && count<=2000,"Invalid pack file count.");
    let at=6;const entries=[];
    for(let i=0;i<count;i++){
      const len=head[at++],path=decoder.decode(head.subarray(at,at+len));at+=len;
      check(/^mons\/(?:p?s?\d{3}|thumbs)\.bin$/.test(path),"Unsafe pack path.");
      const size=view.getUint32(at,true);at+=4;
      entries.push([path.slice(5),size]);
    }
    for(const [name,size] of entries){
      check(at+size<=file.size,"Truncated pack.");await add(name,file.slice(at,at+size));at+=size;
    }
    check(at===file.size,"Unexpected pack contents.");
  }
  check(!files.length || result.length,"Select at least one normal or shiny sprite file.");
  importedThumbs=thumbs;local=result;
}
el("local-art").onchange=async e=>{
  busy=true;buttons();
  try{await importLocal(e.target.files);say(local.length?"Validated your supplied artwork.":"Using the credited source catalog.");}
  catch(err){local=[];importedThumbs.clear();e.target.value="";say(err.message);}
  finally{busy=false;refresh();}
};
el("use-catalog").onclick=()=>{if(busy)return;local=[];importedThumbs.clear();el("local-art").value="";refresh();say("Using the credited source catalog.");};
function saveZip(region,files,credits){
  files["CREDITS.txt"]=strToU8(credits);
  const blob=new Blob([zipSync(files,{level:3})],{type:"application/zip"});
  const a=document.createElement("a");a.href=URL.createObjectURL(blob);a.download="tamapoke-"+region.toLowerCase()+".zip";a.click();
  setTimeout(()=>URL.revokeObjectURL(a.href),30000);
}
async function portraitAction(write){
  if(!portraits())return "";
  check(pack,"Choose a valid local library first.");
  const name="portraits.bin";
  const old=await game.info(name);
  const match=old?.size===pack.data.length && old.crc===pack.crc;
  let result=match?"matching":old?"different":"missing";
  if(write && !match){
    check(!old || el("portrait-replace").checked,"A different portrait library exists. Back it up before allowing replacement.");
    let sent=0;
    await game.put(name,pack.data,pack.crc,old,n=>{
      sent+=n;progress("Trainer portraits · "+sent+" / "+pack.data.length+" bytes",sent,pack.data.length);
    });
    result="uploaded and verified";
  }
  return pack.count+" portraits "+result+". ";
}
async function run(manual){
  if(busy || (pokemon() && !index) || (!manual && !game))return;
  busy=true;buttons();let session=false,written=0,matched=0;
  try{
    if(!manual){await game.ask("ARTBEGIN",/^ARTBEGIN OK$/);session=true;}
    const receipt=manual?"":await portraitAction(true);
    if(!manual)el("portrait-replace").checked=false;
    const groups=pokemon()?scope():[];
    check(!manual || groups.length===1,"Choose one region for a manual ZIP download.");
    for(const region of groups){
      const rows=await records(region), prefix=region.region+" · ";
      if(!rows.length)continue;
      const previous=manual?null:await game.thumbs();
      const thumbs=previous?readThumbs(previous.data):new Map();
      const files={},credits=["TamaPoke sprite conversion. Indexed RGB565 frames and thumbnails.",
        "Source "+index.revision,"https://github.com/PMDCollab/SpriteCollab/tree/"+index.revision,
        "See license_history/ there for each contributor's terms. Pokémon characters belong to their respective owners."];
      let changed=false, finished=0;
      const total=rows.reduce((n,r)=>n+r.size,0);
      for(const r of rows){
        say(prefix+r.name+" · "+(finished+1)+"/"+rows.length);
        const old=manual?null:await game.info(r.name);
        const match=old?.size===r.size && old.crc===r.crc;
        if(!match || manual || (!r.shiny && !thumbs.has(r.dex))){
          const bytes=await r.get(),thumb=validate(r.name,bytes);
          if(!r.shiny && !thumbs.has(r.dex)){
            const entry=importedThumbs.get(r.dex)||thumb;
            if(entry){thumbs.set(r.dex,entry);changed=true;}
          }
          if(manual){files["mons/"+r.name]=bytes;credits.push(r.name+" "+(r.folder||"user-supplied")+" "+JSON.stringify(r.credits));}
          else if(!match){
            let sent=0;
            await game.put(r.name,bytes,r.crc,old,n=>{sent+=n;progress(prefix+r.name+" · "+sent+" / "+bytes.length+" bytes",sent,bytes.length);});
            written++;
          }
        }
        if(match)matched++;
        finished++;progress(prefix+finished+" of "+rows.length+" files · "+mib(total),finished,rows.length);
      }
      if(changed){
        const bytes=packThumbs(thumbs);
        if(manual)files["mons/thumbs.bin"]=bytes;
        else await game.put("thumbs.bin",bytes,crc32(bytes),previous,()=>{});
      }
      if(manual)saveZip(region.region,files,credits.join("\n"));
    }
    if(session){await game.ask("ARTEND",/^ARTEND OK$/);session=false;}
    say(manual?"ZIP ready. Merge the mons folder on your card. Keep an existing thumbs.bin if it covers other regions.":
      receipt+(pokemon()?"Verified "+written+" uploaded and "+matched+" already present sprite files. ":"")+"Disconnect and restart the game to reload artwork.");
  }catch(e){
    // A timeout may leave the device waiting for payload. Don't send text into it.
    if(session||(!manual && game))await drop();
    say("Stopped. "+e.message+" Verified files can be reused on retry. After an interrupted session allow up to two minutes before reconnecting.");
  }finally{busy=false;buttons();}
}
async function inspectCard(){
  if(!game || busy || (pokemon() && !index))return;
  busy=true;buttons();
  let matched=0, missing=0, different=0, icons=0;
  try{
    await game.ask("ARTBEGIN",/^ARTBEGIN OK$/);
    const receipt=await portraitAction(false);
    const existing=pokemon()?await game.thumbs():null;
    const thumbs=existing?readThumbs(existing.data):new Map();
    for(const region of (pokemon()?scope():[])){
      const rows=await records(region);
      let n=0;
      for(const row of rows){
        const disk=await game.info(row.name);
        if(!disk)missing++;
        else if(disk.size===row.size && disk.crc===row.crc)matched++;
        else different++;
        if(!row.shiny && thumbs.has(row.dex))icons++;
        progress(region.region+" · "+row.name,++n,rows.length);
      }
    }
    await game.ask("ARTEND",/^ARTEND OK$/);
    say("Card check: "+receipt+(pokemon()?matched+" matching, "+missing+" missing, "+different+" different. "+icons+" normal thumbnails present.":""));
  }catch(e){await drop();say("Card check stopped. "+e.message);}
  finally{busy=false;buttons();}
}
el("art-check").onclick=inspectCard;
el("art-send").onclick=()=>run(false);
el("art-download").onclick=()=>run(true);
(async()=>{
  buttons();
  index=json(await download("catalog/index.json",el("sprites").dataset.catalog));
  check(/^[0-9a-f]{40}$/.test(index.revision),"Invalid catalog revision.");
  for(const g of index.regions){
    const option=document.createElement("option");option.value=g.region;
    option.textContent=g.region+" · "+g.normal+"/"+(g.hi-g.lo+1)+" species · "+mib(g.bytes);el("region").append(option);
  }
  el("region").value=index.regions[0].region;refresh();
  say(supported?"Boot into the game and connect with a USB data cable.":"For USB transfer, open desktop Chrome or Edge. Manual ZIP downloads also work here.");
})().catch(e=>say("Catalog unavailable. "+e.message));
