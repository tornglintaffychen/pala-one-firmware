#include "src/web/tarot_upload.h"

#include "src/config.h"
#include "src/lang/join.h"
#include "src/state.h"            // server, FS
#include "src/storage/fs_util.h"  // fsFreeBytesSafe
#include "src/storage/library.h"  // g_library
#include "src/storage/tarot.h"
#include "src/web/chrome.h"

namespace {
struct TarotUpload {
  File   tmpFile;
  String tmpPath;
  int    slot = -1;
  String origName;
  bool   ok = false;
  String error;
};
TarotUpload s_tarot;

const char* kTmp = "/tarot/up.tmp";

String slotMetaPath(int slot) {
  return "/tarot/slot_" + String(slot) + ".name";
}

String sanitizeCardName(const String& raw) {
  String s = raw;
  s.replace("\\", "/");
  int slash = s.lastIndexOf('/');
  if (slash >= 0) s = s.substring(slash + 1);
  s.trim();
  if (s.length() == 0) s = "card";
  if (s.length() > 64) s = s.substring(0, 64);

  String clean;
  clean.reserve(s.length());
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s[i];
    if ((uint8_t)c >= 32 && c != '"' && c != '\\') clean += c;
  }
  return clean.length() ? clean : String("card");
}

String jsonEscape(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (unsigned int i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '\\' || c == '"') { out += '\\'; out += c; }
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if ((uint8_t)c >= 32) out += c;
  }
  return out;
}

void saveSlotName(int slot, const String& name) {
  Tarot::ensureDir();
  String p = slotMetaPath(slot);
  if (FS.exists(p)) FS.remove(p);
  File f = FS.open(p, "w");
  if (f) {
    f.print(name);
    f.close();
  }
}

String loadSlotName(int slot) {
  String p = slotMetaPath(slot);
  if (FS.exists(p)) {
    File f = FS.open(p, "r");
    if (f) {
      String name = f.readString();
      f.close();
      name.trim();
      if (name.length()) return name;
    }
  }
  return "Slot " + String(slot);
}

void removeSlotName(int slot) {
  String p = slotMetaPath(slot);
  if (FS.exists(p)) FS.remove(p);
}

String tarotNavHtml() {
  return Language::join({
    "<a href='/'>", D_WEB_NAV_HOME, "</a>",
    "<a href='/files'>", D_WEB_NAV_FILES, "</a>",
    "<a href='/bookmarks'>", D_WEB_NAV_BOOKMARKS, "</a>",
    "<a href='/list'>", D_WEB_NAV_LIST, "</a>",
    "<a href='/screensavers'>", D_WEB_NAV_SCREENSAVER, "</a>",
    "<a href='/settings'>", D_WEB_NAV_SETTINGS, "</a>",
    "<a href='/reset'>", D_WEB_NAV_FACTORY_RESET, "</a>"
  });
}
}  // namespace

void resetTarotUpload() {
  if (s_tarot.tmpFile) s_tarot.tmpFile.close();
  if (FS.exists(kTmp)) FS.remove(kTmp);
  s_tarot = TarotUpload{};
}

// Converts any image to 250x122, 1-bit, LSB-first XBM (set bit = black pixel,
// matching gfx.drawXBitmap(..., color 0)) in the browser, then uploads it.
static const char kBody[] PROGMEM = R"HTML(
<style>
.t-stats{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:10px;margin-top:12px}
@media(max-width:540px){.t-stats{grid-template-columns:1fr}}
.t-stat{border:1px solid currentColor;border-color:rgba(128,128,128,.25);border-radius:10px;padding:10px 12px}
.t-stat-k{font-size:12px;opacity:.7;margin-bottom:2px}
.t-stat-v{font-size:18px;font-weight:700}
.t-bar{height:6px;background:rgba(128,128,128,.18);border-radius:999px;overflow:hidden;margin-top:10px}
.t-bar>i{display:block;height:100%;background:currentColor;width:0;transition:width .2s}
.t-picker{display:flex;align-items:center;gap:10px;flex-wrap:wrap;border:1px solid rgba(128,128,128,.25);border-radius:10px;padding:10px 12px;margin-top:12px}
.t-fname{font-size:14px;opacity:.75}
.t-opts{display:flex;flex-direction:column;gap:8px;margin-top:12px}
.t-opts label{display:inline-flex;align-items:center;gap:8px;cursor:pointer}
.t-grid{display:flex;flex-wrap:wrap;gap:8px;margin-top:12px}
.t-chip{display:inline-flex;align-items:center;gap:8px;border:1px solid rgba(128,128,128,.25);border-radius:8px;padding:6px 10px;font-size:14px}
.t-chip button{background:none;border:0;color:#b91c1c;font-weight:600;cursor:pointer;padding:0;margin:0}
canvas#pv{display:block;margin-top:14px;border:1px solid rgba(128,128,128,.3);border-radius:8px;image-rendering:pixelated;width:250px;max-width:100%;background:#fff}
#log{white-space:pre-wrap;font:12.5px/1.45 monospace;opacity:.8;margin-top:12px}
</style>

<div class="card">
  <h2>Storage</h2>
  <div class="t-stats">
    <div class="t-stat"><div class="t-stat-k">Cards</div><div class="t-stat-v" id="sCards">0 / 78</div></div>
    <div class="t-stat"><div class="t-stat-k">Free space</div><div class="t-stat-v" id="sFree">0 KB</div></div>
    <div class="t-stat"><div class="t-stat-k">Next slot</div><div class="t-stat-v" id="sNext">#0</div></div>
  </div>
  <div class="t-bar"><i id="sBar"></i></div>
  <p class="muted" id="sCap" style="margin-top:8px">0% of deck slots used.</p>
</div>

<div class="card">
  <h2>Add cards</h2>
  <p class="muted">Convert images to 250&times;122 1-bit XBM in your browser and upload them to the device.</p>

  <div class="t-picker">
    <button type="button" class="btn secondary" id="browse">Browse...</button>
    <span class="t-fname" id="fname">No files selected.</span>
    <input type="file" id="f" accept="image/*" multiple style="display:none">
  </div>

  <div class="stack" style="margin-top:12px">
    <label>Start at slot <input type="number" id="slot" min="0" value="0" style="width:5.5rem"></label>
  </div>

  <div class="t-opts">
    <label><input type="checkbox" id="rot" checked> Rotate 90&deg; (portrait cards)</label>
    <label><input type="checkbox" id="dith" checked> Dither</label>
    <label><input type="checkbox" id="inv"> Invert</label>
  </div>

  <div class="actions" style="margin-top:14px">
    <button type="button" id="go">Convert &amp; upload</button>
  </div>

  <canvas id="pv" width="250" height="122"></canvas>
  <div id="log"></div>
</div>

<div class="card">
  <h2>Uploaded cards</h2>
  <p class="muted" id="listDesc">Cards currently stored on the device.</p>
  <div class="t-grid" id="grid"></div>
</div>

<script>
const W=250,H=122,$=id=>document.getElementById(id);
const log=t=>{$('log').textContent+=t+'\n'};

$('browse').onclick=()=>$('f').click();
$('f').onchange=()=>{
  const files=[...$('f').files];
  if(!files.length){$('fname').textContent='No files selected.';return;}
  $('fname').textContent=files.length===1?files[0].name:files.length+' files selected';
};

async function refresh(){
  const j=await (await fetch('/tarot-list')).json();
  const cards=j.cards||[];
  const usedSlots=cards.map(c=>c.slot);
  const freeKb=Math.round((j.free||0)/1024);
  const pct=j.max?Math.round((cards.length/j.max)*100):0;
  const freeSlot=[...Array(j.max).keys()].find(i=>!usedSlots.includes(i));
  const nextSlot=freeSlot===undefined?0:freeSlot;

  $('sCards').textContent=cards.length+' / '+j.max;
  $('sFree').textContent=freeKb+' KB';
  $('sNext').textContent='#'+nextSlot;
  $('sBar').style.width=pct+'%';
  $('sCap').textContent=pct+'% of deck slots used.';

  $('slot').max=Math.max(0,j.max-1);
  $('slot').value=nextSlot;

  $('grid').innerHTML='';
  if(!cards.length){
    $('listDesc').textContent='No cards uploaded yet.';
    return;
  }
  $('listDesc').textContent=cards.length+' card'+(cards.length===1?'':'s')+' on device.';
  cards.forEach(item=>{
    const d=document.createElement('div');
    d.className='t-chip';
    d.title='Slot #'+item.slot+' — '+item.name;
    const span=document.createElement('span');
    span.textContent=item.name;
    const b=document.createElement('button');
    b.type='button';
    b.textContent='delete';
    b.onclick=async()=>{
      await fetch('/tarot-delete?slot='+item.slot,{method:'POST'});
      refresh();
    };
    d.appendChild(span);
    d.appendChild(b);
    $('grid').appendChild(d);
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
      const fd=new FormData();
      fd.append('f',new Blob([bits]),'card.bin');
      const q='?slot='+encodeURIComponent(slot)+'&name='+encodeURIComponent(f.name);
      const r=await fetch('/tarot-upload'+q,{method:'POST',body:fd});
      log((r.ok?'OK  ':'FAIL ')+f.name+' (slot #'+slot+')'+(r.ok?'':' - '+await r.text()));
      if(!r.ok)break;
    }catch(e){log('FAIL '+f.name+' - '+e);break}
    slot++;
  }
  $('go').disabled=false;refresh();
};
refresh();
</script>
)HTML";

static void handleTarotPage() {
  String subtitle = D_WEB_HOME_FW_PREFIX;
  subtitle += FW_VERSION;
  subtitle += D_WEB_HOME_MIDDOT_SEP;
  subtitle += String(g_library.bookCount);
  subtitle += D_WEB_HOME_BOOKS_SUFFIX;
  subtitle += D_WEB_HOME_MIDDOT_SEP;
  subtitle += D_WEB_HOME_FREE_LABEL;
  subtitle += humanBytes(fsFreeBytesSafe());
  subtitle += " / ";
  subtitle += humanBytes(fsTotalBytesSafe());

  String out = webPageStart(
    "Tarot deck",
    subtitle,
    tarotNavHtml().c_str(),
    true
  );
  out += FPSTR(kBody);
  out += webPageEnd();
  server.send(200, "text/html; charset=utf-8", out);
}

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
    s_tarot.origName = "";
    if (s_tarot.tmpFile) s_tarot.tmpFile.close();

    int slot = server.hasArg("slot") ? server.arg("slot").toInt() : -1;
    if (slot < 0 || slot >= Tarot::MAX_CARDS) { s_tarot.error = "Bad slot"; return; }
    if (fsFreeBytesSafe() < (size_t)(Tarot::CARD_BYTES * 2 + 4096)) {
      s_tarot.error = "Not enough free space";
      return;
    }
    String rawName = server.hasArg("name") ? server.arg("name") : String(up.filename);
    s_tarot.origName = sanitizeCardName(rawName);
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
      if (Tarot::installFromTemp(s_tarot.slot, s_tarot.tmpPath)) {
        saveSlotName(s_tarot.slot, s_tarot.origName);
        s_tarot.ok = true;
      } else {
        s_tarot.error = "File must be exactly 3904 bytes";
      }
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
             ",\"free\":" + String((unsigned long)fsFreeBytesSafe()) + ",\"cards\":[";
  bool first = true;
  for (int i = 0; i < Tarot::MAX_CARDS; i++) {
    if (!Tarot::cardExists(i)) continue;
    if (!first) j += ',';
    j += "{\"slot\":" + String(i) + ",\"name\":\"" + jsonEscape(loadSlotName(i)) + "\"}";
    first = false;
  }
  j += "]}";
  server.send(200, "application/json", j);
}

static void handleTarotDelete() {
  int slot = server.hasArg("slot") ? server.arg("slot").toInt() : -1;
  if (slot < 0 || slot >= Tarot::MAX_CARDS) { server.send(400, "text/plain", "Bad slot"); return; }
  Tarot::deleteCard(slot);
  removeSlotName(slot);
  server.send(200, "text/plain", "OK");
}

void registerTarotRoutes() {
  server.on("/tarot",        HTTP_GET,  handleTarotPage);
  server.on("/tarot-list",   HTTP_GET,  handleTarotList);
  server.on("/tarot-delete", HTTP_POST, handleTarotDelete);
  server.on("/tarot-upload", HTTP_POST, handleTarotUploadDone, handleTarotUploadStream);
}
