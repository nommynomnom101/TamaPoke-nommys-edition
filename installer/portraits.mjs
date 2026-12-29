import {crc32, requireArt as check} from "./sprite-format.mjs";

export function validatePortraits(data) {
  check(data.length>=100 && data.length<=86032,"Portrait file size outside supported range.");
  const view=new DataView(data.buffer,data.byteOffset,data.length);
  const magic=String.fromCharCode(...data.subarray(0,4));
  const legacy=magic==="TPA1";
  const count=legacy?8:view.getUint16(4,true);
  const offset=legacy?12:16, stride=legacy?82:84;
  check(legacy ? view.getUint32(4,false)===0x08101003 :
    magic==="TPA2" && count>0 && count<=1024 && view.getUint16(6,true)===84 && view.getUint32(8,true)===16,
    "Invalid TPA1 or TPA2 header.");
  check(data.length===offset+stride*count && parseInt(crc32(data.subarray(offset)),16)===view.getUint32(offset-4,true),
    "Incorrect portrait length or checksum.");
  const ids=new Set();
  for(let i=0;i<count;i++){
    const row=offset+i*stride, name=row+(legacy?0:2);
    const id=legacy?i:view.getUint16(row,true);
    check(id<1024 && !ids.has(id),"Invalid or duplicate portrait ID.");
    ids.add(id);
    check(data[name] && !data[name+11],"Invalid portrait name.");
    for(let j=0;j<11 && data[name+j];j++)
      check(data[name+j]>=32 && data[name+j]<=126,"Invalid portrait label.");
  }
  return count;
}
