"""Browser tests exercise production code with a gameplay serial peer and synthetic card."""
import argparse
import os, struct, zlib
import functools
import hashlib
import http.server
import json
import threading
import zipfile
from pathlib import Path

from playwright.sync_api import expect, sync_playwright

# This peer accepts only the artwork command vocabulary. It models the staging
# boundary separately from acknowledgments, and recomputes CRC on the saved data.
PEER = r"""
window.files = new Map(); window.fault = ""; window.commands = [];
const crc = bytes => {
  let v=-1; for(const b of bytes){v^=b; for(let i=0;i<8;i++)v=(v>>>1)^((v&1)?0xedb88320:0);}
  return ((~v)>>>0).toString(16).toUpperCase().padStart(8,"0");
};
class Game {
  async open() {
    this.readable = new ReadableStream({start:c=>this.rx=c});
    this.writable = new WritableStream({write:bytes=>this.receive(bytes)});
  }
  line(s){this.rx.enqueue(new TextEncoder().encode(s+"\r\n"));}
  receive(bytes){
    if(this.pending){
      const t=this.pending;
      if(fault==="interrupted"){this.pending=null;this.line("ERR INCOMPLETE_OR_CRC");return;}
      if(bytes.length!==Math.min(2048,t.size-t.at))throw Error("Transfer block size");
      t.data.set(bytes,t.at);t.at+=bytes.length;this.line("#");
      if(t.at===t.size){
        if(crc(t.data)!==t.crc)throw Error("Incorrect payload CRC");
        files.set(t.name,t.data);this.pending=null;this.line("DONE");
      }
      return;
    }
    const cmd=new TextDecoder().decode(bytes).trim();commands.push(cmd);
    if(cmd==="ARTHELLO")return this.line("TAMAPOKE ART2 "+(fault==="no-sd"?"NO_SD":"READY"));
    if(cmd==="ARTBEGIN"){this.session=true;return this.line("ARTBEGIN OK");}
    if(!this.session)throw Error("Missing exclusive session");
    if(cmd==="ARTEND"){this.session=false;return this.line("ARTEND OK");}
    if(cmd==="ARTTHUMBS"){
      const t=files.get("thumbs.bin");if(!t)return this.line("MISSING");
      this.line("ARTDATA "+t.length+" "+crc(t));this.rx.enqueue(t);return this.line("DONE");
    }
    const [,name,size,sum,old]=cmd.split(" ");
    if(cmd.startsWith("ARTINFO ") && /^(p?s?\d{3}|thumbs|portraits)\.bin$/.test(name)){
      const d=files.get(name);return this.line(d?"ARTFILE "+d.length+" "+crc(d):"MISSING");
    }
    if(cmd.startsWith("ARTPUT ") && /^mons\/(p?s?\d{3}|thumbs|portraits)\.bin$/.test(name)){
      const file=name.slice(5), prior=files.get(file);
      if((prior?crc(prior):"NEW")!==old)throw Error("Stale replacement");
      this.pending={name:file,size:+size,crc:sum,data:new Uint8Array(+size),at:0};return this.line("OK");
    }
    throw Error("Unexpected command "+cmd);
  }
  async close(){this.readable=this.writable=null;}
}
Object.defineProperty(navigator,"serial",{value:{async requestPort(){
  if(!navigator.userActivation.isActive)throw Error("Port request outside click");return new Game();
}}});
"""


def suite(browser, url, local):
    page = browser.new_page()
    page.add_init_script(PEER)
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    raw = "**/sprite/**/*-Anim.png"
    checkout = Path(os.environ.get("TAMA_SPRITE_CACHE","build/collab"))
    if local and checkout.is_dir():
        def cached(route):
            relative = route.request.url.split("/sprite/", 1)[1]
            route.fulfill(body=(checkout / "sprite" / relative).read_bytes(),
                          content_type="image/png", headers={"Access-Control-Allow-Origin": "*"})
        page.route(raw, cached)
    page.goto(url)
    status = page.locator("#art-status")
    choose = page.locator("#region")
    connect = page.locator("#art-connect")
    send = page.locator("#art-send")
    expect(choose.locator("option")).to_have_count(8)
    choose.select_option("SINNOH")
    expect(page.locator("#art-coverage")).to_contain_text("3 normal · 1 shiny")
    expect(send).to_be_disabled()
    page.evaluate("fault='no-sd'")
    connect.click()
    expect(status).to_contain_text("FAT32")
    page.evaluate("fault=''")
    connect.click()
    expect(send).to_be_enabled()
    expect(page.locator("#install")).to_be_disabled()
    page.route(raw, lambda route: route.fulfill(body=b"invalid", content_type="image/png",
                                               headers={"Access-Control-Allow-Origin": "*"}), times=1)
    send.click()
    expect(status).to_contain_text("integrity check failed", timeout=60000)
    assert page.evaluate("files.size") == 0
    connect.click()
    page.evaluate("fault='interrupted'")
    send.click()
    expect(status).to_contain_text("Upload interrupted", timeout=120000)
    assert page.evaluate("files.size") == 0
    page.evaluate("fault=''")
    connect.click()
    send.click()
    expect(status).to_contain_text("Verified 4 uploaded and 0 already present", timeout=180000)
    index = page.request.get(url+"catalog/index.json").json()
    region = next(g for g in index["regions"] if g["region"] == "SINNOH")
    raw_catalog = page.request.get(url+"catalog/"+region["file"]).body()
    assert hashlib.sha256(raw_catalog).hexdigest() == region["hash"]
    rows = json.loads(raw_catalog)
    digests = page.evaluate("""async()=>Object.fromEntries(await Promise.all([...files].map(async ([name,data])=>
      [name,[...new Uint8Array(await crypto.subtle.digest('SHA-256',data))].map(b=>b.toString(16).padStart(2,'0')).join('')])) )""")
    for row in rows:
        name = ("ps" if row["shiny"] else "p") + f"{row['dex']:03}.bin"
        assert digests[name] == row["sha256"]
    assert len(digests) == 5 and "thumbs.bin" in digests
    writes = page.evaluate("commands.filter(c=>c.startsWith('ARTPUT ')).length")
    page.locator("#art-check").click()
    expect(status).to_contain_text("4 matching, 0 missing, 0 different. 3 normal thumbnails")
    assert page.evaluate("commands.filter(c=>c.startsWith('ARTPUT ')).length") == writes
    # Keep a pre-existing regional thumbnail when adding unrelated personal files.
    send.click()
    expect(status).to_contain_text("Verified 0 uploaded and 4 already present")
    page.get_by_text("Manual SD copy and personal packs", exact=True).click()
    with page.expect_download() as dl:
        page.locator("#art-download").click()
    with zipfile.ZipFile(dl.value.path()) as archive:
        assert {"mons/"+f for f in digests} | {"CREDITS.txt"} == set(archive.namelist())
    choose.select_option("ALOLA")
    valid = b"TPK2\x01\x01\x00\xff\xff\x00\x02\x01\x01\x32\x00\x00\xff"
    picker = page.locator("#local-art")
    for name, data in [("p810.bin", valid), ("p809.bin", valid[:-1]), ("ps809.bin", valid[:-1]+b"\x03"),
                       ("p809.bin", valid[:3]), ("p809.bin", valid[:4]+b"\xff"+valid[5:])]:
        picker.set_input_files(dict(name=name,mimeType="application/octet-stream",buffer=data))
        expect(picker).to_have_value("")
    picker.set_input_files(dict(name="p809.bin",mimeType="application/octet-stream",buffer=valid))
    expect(status).to_contain_text("Validated")
    send.click()
    expect(status).to_contain_text("Verified 1 uploaded")
    assert page.evaluate("""()=>{const d=files.get('thumbs.bin'),v=new DataView(d.buffer);
      return Array.from({length:809},(_,i)=>v.getUint32(6+4*i,true)).filter(Boolean).length;}""")==4
    mode=page.locator("#art-mode")
    mode.select_option("portraits")
    expect(page.locator("#clean")).to_be_disabled()
    pack=page.locator("#portrait-pack")
    summary=page.locator("#portrait-summary")
    def supply(data):
        pack.set_input_files(dict(name="portraits.bin",mimeType="application/octet-stream",buffer=data))
    def extended(ids):
        rows=b"".join(struct.pack("<H",i)+b"A"+bytes(81) for i in ids)
        return struct.pack("<4sHHII",b"TPA2",len(ids),84,16,zlib.crc32(rows))+rows
    for bad in (extended([1,1]),extended([1024]),extended(range(1025)),extended([1])[:-1],extended([1])[:-1]+b"x"):
        supply(bad)
        expect(pack).to_have_value("")
        expect(send).to_be_disabled()
    rows=(b"A"+bytes(81))*8
    legacy=struct.pack("<4s4BI",b"TPA1",8,16,16,3,zlib.crc32(rows))+rows
    supply(legacy)
    expect(summary).to_contain_text("8 portraits")
    page.evaluate("commands.length=0")
    send.click()
    expect(status).to_contain_text("8 portraits uploaded and verified")
    page.locator("#art-check").click()
    expect(status).to_contain_text("8 portraits matching")
    supply(extended(range(1024)))
    expect(summary).to_contain_text("1024 portraits")
    send.click()
    expect(status).to_contain_text("different portrait library")
    assert page.evaluate("files.get('portraits.bin').length")==668
    connect.click()
    page.locator("#portrait-replace").check()
    send.click()
    expect(status).to_contain_text("1024 portraits uploaded and verified")
    assert page.evaluate("files.get('portraits.bin').length")==86032
    assert page.evaluate("commands.every(c=>/^(ARTHELLO|ARTBEGIN|ARTEND|ARTINFO portraits[.]bin|ARTPUT mons[/]portraits[.]bin .*)$/.test(c))")
    mode.select_option("both")
    send.click()
    expect(status).to_contain_text("1024 portraits matching. Verified 0 uploaded and 1 already present")
    print("PASS portrait-only, malformed input, replacement consent, TPA1, TPA2 maximum, combined artwork")
    connect.click()
    expect(page.locator("#install")).to_be_enabled()
    assert not errors, errors
    page.close()
    print("PASS full Sinnoh source conversion, artist ZIP, USB transfer, resume, CRC, rejection, missing SD and thumbnail merge")


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--live",action="store_true")
    parser.add_argument("--channel",default="chrome")
    parser.add_argument("--folder",default="site")
    args=parser.parse_args()
    url="https://nommynomnom101.github.io/TamaPoke-nommys-edition/"
    if not args.live:
        handler=functools.partial(http.server.SimpleHTTPRequestHandler,directory="build")
        server=http.server.ThreadingHTTPServer(("127.0.0.1",0),handler)
        threading.Thread(target=server.serve_forever,daemon=True).start()
        url=f"http://127.0.0.1:{server.server_port}/{args.folder}/"
    with sync_playwright() as pw:
        browser=pw.chromium.launch(channel=args.channel)
        suite(browser,url,not args.live)
        browser.close()
