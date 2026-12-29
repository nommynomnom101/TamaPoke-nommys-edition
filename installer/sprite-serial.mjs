import { crc32, requireArt as check } from "./sprite-format.mjs";

const encoder=new TextEncoder(), decoder=new TextDecoder();
const delayError=(what,ms)=>new Error(what+" timed out after "+ms/1000+" seconds. Boot into gameplay, reconnect and retry.");
async function timed(promise,what,ms=12000) {
  let timer;
  try{return await Promise.race([promise,new Promise((_,reject)=>{
    timer=setTimeout(()=>reject(delayError(what,ms)),ms);
  })]);}finally{clearTimeout(timer);}
}
const messages={
  PATH:"Unsupported artwork path. Trainer uploads require Tide 5 or compatible firmware.",
  RECOVERY:"Preserve the card and its backup files. Check the interrupted artwork replacement before retrying.",
  NO_SD:"Insert a writable FAT32 microSD and restart the game.",
  BACKUP_LOCKED:"A storage session is active. Finish it or wait two minutes, then reconnect.",
  WRITE_OPEN:"Cannot write the card. Check its write protection and free space.",
  READ_ONLY:"The card refused a write. Check write protection.",
  NO_SPACE:"Insufficient space on the microSD for a staged file.",
  CHANGED:"The previous file changed. Reconnect to inspect it before retrying.",
  NO_SESSION:"The art session expired. Reconnect to resume.",
  INCOMPLETE_OR_CRC:"Upload interrupted or readback differs. Reconnect and retry."
};
export class GamePort {
  constructor(port){this.port=port;this.buffer=new Uint8Array();}
  async open(){
    await this.port.open({baudRate:115200,bufferSize:16384});
    this.reader=this.port.readable.getReader();this.writer=this.port.writable.getWriter();
    await this.command("ARTHELLO");
    const line=await this.line(/^(TAMAPOKE ART2 |AUTHORITY:)/);
    check(!line.startsWith("AUTHORITY:"),"This firmware blocks USB art uploads. Use manual card copy or review the rc.2 firmware update.");
    check(line==="TAMAPOKE ART2 READY",messages[line.endsWith("LOCKED")?"BACKUP_LOCKED":"NO_SD"]);
  }
  async command(text){await timed(this.writer.write(encoder.encode(text+"\n")),"Command");}
  async more(){
    const {done,value}=await timed(this.reader.read(),"Gameplay USB response");
    check(!done && value,"USB disconnected.");
    this.buffer=value;
  }
  async line(accepted){
    let text="", start=Date.now();
    while(Date.now()-start<20000){
      if(!this.buffer.length)await this.more();
      const lf=this.buffer.indexOf(10), n=lf<0?this.buffer.length:lf;
      text+=decoder.decode(this.buffer.subarray(0,n));
      this.buffer=this.buffer.subarray(lf<0?n:n+1);
      check(text.length<4096,"Unexpected USB data. Restart in gameplay mode.");
      if(lf<0)continue;
      const line=text.trim();text="";
      if(line.startsWith("ERR"))throw Error(messages[line.split(" ")[1]]||line);
      if(accepted.test(line))return line;
    }
    throw delayError("Gameplay handshake",20000);
  }
  async ask(command,accepted){await this.command(command);return this.line(accepted);}
  async info(name){
    const s=await this.ask("ARTINFO "+name,/^(MISSING|ARTFILE \d+ [0-9A-F]{8})$/);
    if(s==="MISSING")return null;
    const [,size,crc]=s.split(" ");return {size:+size,crc};
  }
  async thumbs(){
    const line=await this.ask("ARTTHUMBS",/^(MISSING|ARTDATA \d+ [0-9A-F]{8})$/);
    if(line==="MISSING")return null;
    const [,length,crc]=line.split(" ");
    check(+length>0 && +length<=4194304,"Invalid thumbnail download size.");
    const data=new Uint8Array(+length);let at=0;
    while(at<data.length){
      if(!this.buffer.length)await this.more();
      const n=Math.min(this.buffer.length,data.length-at);
      data.set(this.buffer.subarray(0,n),at);at+=n;this.buffer=this.buffer.subarray(n);
    }
    await this.line(/^DONE$/);check(crc32(data)===crc,"Existing thumbnail checksum failed.");
    return {data,crc};
  }
  async put(name,data,crc,old,progress){
    await this.ask("ARTPUT mons/"+name+" "+data.length+" "+crc+" "+(old?.crc||"NEW"),/^OK$/);
    for(let at=0;at<data.length;at+=2048){
      const chunk=data.subarray(at,at+2048);
      await timed(this.writer.write(chunk),"Sending artwork");
      await this.line(/^#$/);progress(chunk.length);
    }
    await this.line(/^DONE$/);
    const saved=await this.info(name);
    check(saved?.size===data.length && saved.crc===crc,"Artwork readback failed: "+name);
  }
  async close(){
    try{await this.reader?.cancel();}catch{}
    try{this.reader?.releaseLock();}catch{}
    try{this.writer?.releaseLock();}catch{}
    try{if(this.port.readable||this.port.writable)await this.port.close();}catch{}
  }
}
