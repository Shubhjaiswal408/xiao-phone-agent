#pragma once
static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Phone Agent</title><style>
:root{color-scheme:dark}*{box-sizing:border-box}
body{margin:0 auto;max-width:560px;padding:20px 16px 40px;background:#101214;color:#eceff1;font:16px/1.45 system-ui,sans-serif}
h1{font-size:22px;margin:0}#st{color:#9aa4ab;margin:4px 0 16px}#st.ok{color:#6fd38c}
textarea{width:100%;min-height:92px}textarea,input{padding:12px;border-radius:12px;border:1px solid #38414a;background:#181c20;color:inherit;font:inherit}
button{min-height:48px;padding:0 16px;border-radius:12px;border:1px solid #38414a;background:#20262b;color:inherit;font:inherit}
button:disabled{opacity:.45}.row{display:flex;gap:8px;margin:10px 0;flex-wrap:wrap}#go{flex:1;background:#eceff1;color:#101214;font-weight:600}
input{flex:1;min-width:0;min-height:48px}#pair{border:1px solid #38414a;border-radius:12px;padding:14px;margin-bottom:16px}#pair ol{padding-left:20px}#stop{background:#d93a2f;border-color:#d93a2f;color:#fff;font-weight:600}#msg{color:#ffb4a9;min-height:1.4em}
#log{list-style:none;margin:12px 0;padding:0}#log li{padding:8px 0;border-top:1px solid #262d33;white-space:pre-wrap;overflow-wrap:anywhere}
#pic{width:100%;max-width:300px;border-radius:16px;display:block;touch-action:none}summary{padding:12px 0;color:#9aa4ab}small{color:#9aa4ab}
</style></head><body><h1>Phone Agent</h1><p id="st">Connecting…</p>
<section id="pair" hidden><b>Connect a phone (once)</b><ol><li>On the phone: Settings → Developer options → Wireless debugging: on.</li>
<li>Tap “Pair device with pairing code” and keep that box open.</li><li>Type the 6 digits here, on another device or in split screen.</li></ol>
<div class="row"><input id="code" inputmode="numeric" maxlength="6" placeholder="6-digit code" aria-label="Pairing code"><button id="dopair">Pair</button></div><p id="pm" role="status"></p></section>
<textarea id="t" maxlength="1000" placeholder="What should the phone do? e.g. Open YouTube and search for techiesms"></textarea>
<div class="row"><button id="go">Start</button><button id="stop">Stop</button></div><div id="msg" role="status"></div>
<div class="row" id="ex"></div><ol id="log"></ol>
<details id="live"><summary>Live screen (open this page on another device)</summary>
<div class="row"><button data-do="home">Home</button><button data-do="back">Back</button><button data-do="key recents">Recents</button></div>
<img id="pic" alt="Phone screen; tap to tap, drag to swipe"></details>
<small>Screenshots go to Google Gemini while a task runs. Close bank, OTP and private screens first. The BOOT button on the XIAO also stops it.</small>
<script>
const $=i=>document.getElementById(i);
if(location.hash.length>1){localStorage.token=location.hash.slice(1);history.replaceState(0,"","/")}
const H={"X-Token":localStorage.token||""};
async function post(p,b){try{const r=await fetch(p,{method:"POST",headers:{...H,"Content-Type":"text/plain"},body:b||""});$("msg").textContent=r.ok?"":await r.text();return r.ok}catch{$("msg").textContent="The XIAO does not answer."}}
$("go").onclick=()=>post("/api/run",$("t").value);$("stop").onclick=()=>post("/api/stop");
for(const e of ["Open Settings and go to Wi-Fi","Open the calculator and work out 25 x 48","Open YouTube and search for techiesms"]){const b=document.createElement("button");b.textContent=e;b.onclick=()=>{$("t").value=e};$("ex").append(b)}
document.querySelectorAll("[data-do]").forEach(b=>b.onclick=()=>post("/api/do",b.dataset.do));
$("dopair").onclick=()=>post("/api/pair",$("code").value.trim());
async function pairing(on){$("pair").hidden=!on;if(on)$("pm").textContent=await(await fetch("/api/pair")).text()}
let seen="";
async function poll(){try{const r=await fetch("/api/state",{headers:H});if(r.status==403){$("st").textContent="Use the page the XIAO opens on the phone.";$("go").disabled=true;await pairing((await(await fetch("/api/pair")).text())!="Connected.")}
else{const s=await r.json();$("st").textContent=s.problem||("Connected to "+s.phone+(s.running?" · working…":" · ready"));$("st").className=s.problem?"":"ok";
$("go").disabled=s.running||!!s.problem;await pairing(!!s.problem);const k=JSON.stringify(s.log);if(k!=seen){seen=k;$("log").replaceChildren(...s.log.map(l=>{const li=document.createElement("li");li.textContent=l;return li}).reverse())}}}
catch{$("st").textContent="The XIAO does not answer.";$("st").className=""}setTimeout(poll,1000)}
poll();
async function pic(){if($("live").open&&!document.hidden)try{const r=await fetch("/api/shot.png",{headers:H});if(r.ok){const o=$("pic").src;$("pic").src=URL.createObjectURL(await r.blob());if(o)URL.revokeObjectURL(o)}}catch{}setTimeout(pic,500)}
pic();
let d;const at=e=>{const r=$("pic").getBoundingClientRect();return[Math.round((e.clientX-r.left)/r.width*1000),Math.round((e.clientY-r.top)/r.height*1000)]};
$("pic").onpointerdown=e=>{e.preventDefault();d=at(e)};
$("pic").onpointerup=e=>{if(!d)return;const u=at(e);post("/api/do",Math.hypot(u[0]-d[0],u[1]-d[1])<20?"tap "+u.join(" "):"swipe "+d.join(" ")+" "+u.join(" "));d=null};
</script></body></html>)HTML";
