#include "src/web/tarot_upload.h"

#include "src/config.h"
#include "src/state.h"            // server, FS
#include "src/storage/fs_util.h"  // fsFreeBytesSafe
#include "src/storage/tarot.h"

namespace {
struct TarotUpload {
  File   tmpFile;
  String tmpPath;
  int    slot = -1;
  bool   ok = false;
  String error;
};
TarotUpload s_tarot;

const char* kTmp = "/tarot/up.tmp";
}  // namespace

void resetTarotUpload() {
  if (s_tarot.tmpFile) s_tarot.tmpFile.close();
  if (FS.exists(kTmp)) FS.remove(kTmp);
  s_tarot = TarotUpload{};
}

// Converts any image to 250x122, 1-bit, LSB-first XBM (set bit = black pixel,
// matching gfx.drawXBitmap(..., color 0)) in the browser, then uploads it.
static const char kPage[] PROGMEM = R"HTML(<!doctype html>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Tarot deck</title>
<style>
body{font:16px system-ui,sans-serif;max-width:640px;margin:1rem auto;padding:0 1rem}
button,input{font:inherit;margin:.2rem 0}
#grid{display:flex;flex-wrap:wrap;gap:.4rem}
.c{border:1px solid #888;border-radius:6px;padding:.2rem .5rem}
.c button{border:0;background:none;color:#c00;cursor:pointer}
#log{white-space:pre-wrap;font:13px monospace}
canvas{border:1px solid #888;image-rendering:pixelated;width:250px;max-width:100%}
</style>
<h1>Tarot deck</h1>
<p id="info">Loading...</p>
<div id="grid"></div>
<h2>Add cards</h2>
<p><input type="file" id="f" accept="image/*" multiple></p>
<p><label>Start at slot <input type="number" id="slot" min="0" value="0" style="width:4rem"></label></p>
<p>
<label><input type="checkbox" id="rot" checked> Rotate 90&deg; (portrait cards)</label><br>
<label><input type="checkbox" id="dith" checked> Dither</label><br>
<label><input type="checkbox" id="inv"> Invert</label>
</p>
<p><button id="go">Convert &amp; upload</button></p>
<canvas id="pv" width="250" height="122"></canvas>
<div id="log"></div>
<script>
const W=250,H=122,$=id=>document.getElementById(id);
const log=t=>{$('log').textContent+=t+'\n'};
async function refresh(){
  const j=await (await fetch('/tarot-list')).json();
  $('info').textContent=j.slots.length+' / '+j.max+' cards, '+Math.round(j.free/1024)+' KB free';
  $('slot').max=j.max-1;
  const free=[...Array(j.max).keys()].find(i=>!j.slots.includes(i));
  $('slot').value=free===undefined?0:free;
  $('grid').innerHTML='';
  j.slots.forEach(s=>{
    const d=document.createElement('div');d.className='c';d.textContent='#'+s+' ';
    const b=document.createElement('button');b.textContent='delete';
    b.onclick=async()=>{await fetch('/tarot-delete?slot='+s,{method:'POST'});refresh()};
    d.appendChild(b);$('grid').appendChild(d);
  });
}
async function convert(file){
  const bmp=await createImageBitmap(file),rot=$('rot').checked;
  const c=$('pv'),x=c.getContext('2d');
  x.fillStyle='#fff';x.fillRect(0,0,W,H);
  const s=rot?Math.min(W/bmp.height,H/bmp.width):Math.min(W/bmp.width,H/bmp.height);
  x.save();x.translate(W/2,H/2);if(rot)x.rotate(Math.PI/2);
  x.drawImage(bmp,-bmp.width*s/2,-bmp.height*s/2,bmp.width*s,bmp.height*s);x.restore();
  const d=x.getImageData(0,0,W,H).data,g=new Float32Array(W*H);
  for(let i=0;i<W*H;i++)g[i]=.299*d[4*i]+.587*d[4*i+1]+.114*d[4*i+2];
  const out=new Uint8Array(32*H),inv=$('inv').checked,dith=$('dith').checked;
  for(let y=0;y<H;y++)for(let px=0;px<W;px++){
    const i=y*W+px,o=g[i],n=o<128?0:255,e=o-n;
    if(dith){
      if(px+1<W)g[i+1]+=e*7/16;
      if(y+1<H){
        if(px>0)g[i+W-1]+=e*3/16;
        g[i+W]+=e*5/16;
        if(px+1<W)g[i+W+1]+=e/16;
      }
    }
    if((n===0)!==inv)out[y*32+(px>>3)]|=1<<(px&7);
    const v=((n===0)!==inv)?0:255,k=4*i;
    d[k]=d[k+1]=d[k+2]=v;d[k+3]=255;
  }
  x.putImageData(new ImageData(d,W,H),0,0);
  return out;
}
$('go').onclick=async()=>{
  const files=[...$('f').files].sort((a,b)=>a.name.localeCompare(b.name,undefined,{numeric:true}));
  if(!files.length)return log('Pick some images first.');
  $('go').disabled=true;$('log').textContent='';
  let slot=+$('slot').value;
  for(const f of files){
    try{
      const bits=await convert(f);
      const fd=new FormData();fd.append('f',new Blob([bits]),'card.bin');
      const r=await fetch('/tarot-upload?slot='+slot,{method:'POST',body:fd});
      log((r.ok?'OK  #':'FAIL #')+slot+' '+f.name+(r.ok?'':' - '+await r.text()));
      if(!r.ok)break;
    }catch(e){log('FAIL '+f.name+' - '+e);break}
    slot++;
  }
  $('go').disabled=false;refresh();
};
refresh();
</script>
)HTML";

static void handleTarotUploadDone() {
  if (!s_tarot.ok) {
    server.send(400, "text/plain; charset=utf-8",
                s_tarot.error.length() ? s_tarot.error : String("Upload failed"));
    return;
  }
  server.send(200, "text/plain; charset=utf-8", "OK");
}

static void handleTarotUploadStream() {
  HTTPUpload& up = server.upload();

  if (up.status == UPLOAD_FILE_START) {
    s_tarot.ok = false;
    s_tarot.error = "";
    s_tarot.slot = -1;
    if (s_tarot.tmpFile) s_tarot.tmpFile.close();

    int slot = server.hasArg("slot") ? server.arg("slot").toInt() : -1;
    if (slot < 0 || slot >= Tarot::MAX_CARDS) { s_tarot.error = "Bad slot"; return; }
    if (fsFreeBytesSafe() < (size_t)(Tarot::CARD_BYTES * 2 + 4096)) {
      s_tarot.error = "Not enough free space";
      return;
    }
    s_tarot.slot = slot;
    Tarot::ensureDir();
    s_tarot.tmpPath = kTmp;
    if (FS.exists(s_tarot.tmpPath)) FS.remove(s_tarot.tmpPath);
    s_tarot.tmpFile = FS.open(s_tarot.tmpPath, "w");
    if (!s_tarot.tmpFile) s_tarot.error = "Cannot create temp file";
  }
  else if (up.status == UPLOAD_FILE_WRITE) {
    if (s_tarot.error.length() > 0) return;
    if (s_tarot.tmpFile && up.currentSize > 0) {
      if (s_tarot.tmpFile.size() + up.currentSize > (size_t)Tarot::CARD_BYTES) {
        s_tarot.tmpFile.close();
        if (FS.exists(s_tarot.tmpPath)) FS.remove(s_tarot.tmpPath);
        s_tarot.error = "File must be exactly 3904 bytes";
        return;
      }
      if (s_tarot.tmpFile.write(up.buf, up.currentSize) != up.currentSize) {
        s_tarot.tmpFile.close();
        if (FS.exists(s_tarot.tmpPath)) FS.remove(s_tarot.tmpPath);
        s_tarot.error = "Write failed";
      }
    }
  }
  else if (up.status == UPLOAD_FILE_END) {
    if (s_tarot.tmpFile) s_tarot.tmpFile.close();
    if (s_tarot.error.length() == 0 && s_tarot.slot >= 0) {
      if (Tarot::installFromTemp(s_tarot.slot, s_tarot.tmpPath)) s_tarot.ok = true;
      else s_tarot.error = "File must be exactly 3904 bytes";
    } else if (s_tarot.tmpPath.length() && FS.exists(s_tarot.tmpPath)) {
      FS.remove(s_tarot.tmpPath);
    }
    s_tarot.tmpPath = "";
  }
  else if (up.status == UPLOAD_FILE_ABORTED) {
    if (s_tarot.tmpFile) s_tarot.tmpFile.close();
    if (s_tarot.tmpPath.length() && FS.exists(s_tarot.tmpPath)) FS.remove(s_tarot.tmpPath);
    s_tarot.tmpPath = "";
    s_tarot.ok = false;
    s_tarot.error = "Upload aborted";
  }
}

static void handleTarotList() {
  String j = "{\"max\":" + String(Tarot::MAX_CARDS) +
             ",\"free\":" + String((unsigned long)fsFreeBytesSafe()) + ",\"slots\":[";
  bool first = true;
  for (int i = 0; i < Tarot::MAX_CARDS; i++) {
    if (!Tarot::cardExists(i)) continue;
    if (!first) j += ',';
    j += String(i);
    first = false;
  }
  j += "]}";
  server.send(200, "application/json", j);
}

static void handleTarotDelete() {
  int slot = server.hasArg("slot") ? server.arg("slot").toInt() : -1;
  if (slot < 0 || slot >= Tarot::MAX_CARDS) { server.send(400, "text/plain", "Bad slot"); return; }
  Tarot::deleteCard(slot);
  server.send(200, "text/plain", "OK");
}

void registerTarotRoutes() {
  server.on("/tarot",        HTTP_GET,  []() { server.send(200, "text/html; charset=utf-8", kPage); });
  server.on("/tarot-list",   HTTP_GET,  handleTarotList);
  server.on("/tarot-delete", HTTP_POST, handleTarotDelete);
  server.on("/tarot-upload", HTTP_POST, handleTarotUploadDone, handleTarotUploadStream);
}
