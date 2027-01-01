// The page itself. It holds no data: all of that comes from /charmy/api.
#pragma once
#include <pgmspace.h>

namespace charmy {
const char kPageHtml[] PROGMEM = R"html(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Charmy</title>
<style>
:root{color-scheme:dark;--back:#222;--panel:#2e2e2e;--line:#4a4a4a;--text:#f2f2f2;--soft:#b8b8b8;--lit:#ffb347;--bad:#ff8a80}
*{box-sizing:border-box}
[hidden]{display:none!important}
body{margin:0;background:var(--back);color:var(--text);font:16px/1.5 Verdana,Geneva,sans-serif}
main{max-width:30rem;margin:0 auto;padding:1.25rem 1rem 3rem}
h1{font-size:1.5rem;line-height:1.25;margin:1.25rem 0 .5rem}
h2{font-size:1.05rem;margin:2.25rem 0 .25rem}
p{margin:.5rem 0}
#wait{display:inline-block;width:1rem;height:1rem;margin-left:.6rem;border:2px solid var(--line);border-top-color:var(--text);border-radius:50%;animation:spin 1s linear infinite}
@keyframes spin{to{transform:rotate(1turn)}}
@media(prefers-reduced-motion:reduce){#wait{animation-duration:6s}}
.soft{color:var(--soft);font-size:.875rem}
.bad{color:var(--bad)}
button,.go{display:inline-block;font:inherit;color:var(--text);background:#444;border:0;border-radius:1.5rem;padding:.6rem 1.2rem;margin:.5rem .4rem 0 0;cursor:pointer;text-decoration:none}
.go{background:var(--lit);color:#1c1200;font-weight:700}
button:disabled{opacity:.5;cursor:default}
:focus-visible{outline:3px solid #8ecbff;outline-offset:2px}
input[type=text],input[type=password]{font:inherit;width:100%;color:var(--text);background:#111;border:1px solid var(--line);border-radius:.4rem;padding:.55rem .7rem}
input[type=range]{width:100%;accent-color:var(--lit)}
.row{display:flex;gap:.75rem;padding:.7rem 0;border-top:1px solid var(--line)}
.row input{flex:none;width:1.3rem;height:1.3rem;margin:.1rem 0 0;accent-color:var(--lit)}
.row small{display:block;color:var(--soft);font-size:.8125rem}
.field{display:block;margin:1rem 0}
#code{font-size:2rem;font-weight:700;letter-spacing:.12em;margin:.25rem 0}
details{margin-top:2.25rem;color:var(--soft)}
summary{cursor:pointer}
#log{list-style:none;margin:.5rem 0;padding:0}
#log li{padding:.35rem 0;border-top:1px solid var(--line);font-size:.875rem}
</style>
</head>
<body>
<main>
<h1><span id="head" role="status">Reading the light</span><span id="wait" aria-hidden="true"></span></h1>
<p id="say"></p>
<p id="trouble" class="bad" role="alert"></p>

<form id="pin" hidden>
<label class="field">Settings PIN<input type="password" name="pin" maxlength="4" inputmode="numeric" autocomplete="off"></label>
<button class="go">Unlock</button>
</form>

<div id="linking" hidden>
<p id="code"></p>
<a class="go" id="open" target="_blank" rel="noopener noreferrer">Open Charmy to confirm</a>
</div>
<div id="acts"></div>

<form id="allow" hidden>
<h2>What Charmy may do</h2>
<p class="soft">All of this is off until you allow it. Only this page can change it.</p>
<div id="rows"></div>
<label class="field"><span id="maxsay"></span><input type="range" name="max" min="1" max="100"></label>
<label class="field">Name on your Charmy dashboard<input type="text" name="name" maxlength="32"></label>
<button class="go">Save</button> <span id="saved" class="soft" role="status"></span>
</form>

<details id="recent" hidden>
<summary>Recent commands from Charmy</summary>
<ul id="log"></ul>
</details>

<p id="open-warn" class="soft" hidden>This light has no settings PIN, so anyone on your network can change this page. You can set one in WLED under Config, Security &amp; Updates.</p>
<details id="more" hidden>
<summary>Server</summary>
<form id="server">
<label class="field">Address<input type="text" name="server" maxlength="71" autocapitalize="off" spellcheck="false"></label>
<p class="soft">Only change this for testing. Changing it ends the link.</p>
<button>Change server</button>
</form>
</details>
<details id="wipe" hidden>
<summary>Give this light away</summary>
<p>A factory reset erases your Wi-Fi password, presets, and all other settings, and unlinks the light from Charmy. Only the LED setup stays, so the light works for its next owner. Custom LED maps are erased too.</p>
<button id="reset">Factory reset</button>
</details>

<p><a href="/" style="color:var(--soft)">Back to WLED</a></p>
</main>
<script>
const $=i=>document.getElementById(i),ROWS=[
["Power and brightness","On, off, and how bright"],
["Color, effect, and palette","Includes short flashes of a color"],
["Strobing effects","Effects that strobe or blink fast. These can trigger seizures in some people."],
["Presets","Applies any preset you saved, even one that strobes"],
["Tell Charmy when the light changes","So a change here can start one of your flows"],
["Tell Charmy about button presses","So a button on the light can start one of your flows"]];
const TROUBLE={wifi:"The light is not on Wi-Fi. It will try again.",time:"The light could not get the time from the internet, which it needs to connect safely. It will try again.",
server:"The light could not reach the server. It will try again.",certificate:"The server could not prove who it is, so the light did not connect. If this lasts, the light may need a firmware update.",
answer:"The server's answer made no sense. The light will try again. If this lasts, the light may need a firmware update.",busy:"The server is busy. The light will try again.",
boards:"Another board is connected with this light's link. If you copied this board, disconnect here and connect again.",
lights:"That channel has as many lights as it can hold. Remove one on your Charmy dashboard, then connect again.",expired:"The code ran out before it was used. Connect again for a new one.",
memory:"The light does not have enough free memory to connect. It will try again.",saved:"The light could not save this, so a restart will undo it."};
let s,timer,drawn="",dirty=false;
ROWS.forEach(([a,b],i)=>{const l=document.createElement("label"),c=document.createElement("input"),t=document.createElement("span"),m=document.createElement("small");
l.className="row";c.type="checkbox";c.name="r"+i;t.textContent=a;m.textContent=b;t.append(m);l.append(c,t);$("rows").append(l)});
const f=$("allow"),maxSay=()=>$("maxsay").textContent="Brightest Charmy may set: "+f.max.value+"%";
f.oninput=()=>{dirty=true;$("saved").textContent="";maxSay()};
async function call(o){
 clearTimeout(timer);
 let ms=5000;
 try{
  const r=await fetch("/charmy/api",{method:"POST",body:new URLSearchParams(o)});
  if(r.status==401){locked(o.do=="pin");return false}
  if(r.status==403){show("Open this page another way","Use the light's IP address or its .local name.");return false}
  if(!r.ok)throw 0;
  s=await r.json();draw();
  if(["starting","linking","connecting"].includes(s.phase))ms=1500;
  return s.ok;
 }catch{show("Can't reach the light","Check that it has power and that you are on the same network.");return false}
 finally{if($("pin").hidden)timer=setTimeout(()=>document.hidden?wait():call({do:"status"}),ms)}
}
const REFUSED={not_allowed:"not allowed here",not_found:"no such thing on this light",unsupported:"this firmware cannot do it",bad_value:"the command made no sense",busy:"too many at once",expired:"it came too late",failed:"it did not work"};
const hex=v=>"#"+v.toString(16).padStart(6,"0"),SAY={on:()=>"Turn on",off:()=>"Turn off",toggle:()=>"Turn on or off",bri:v=>"Brightness "+v+"%",color:v=>"Color "+hex(v),flash:v=>"Flash "+hex(v),fx:(v,n)=>"Effect "+(n||v),pal:(v,n)=>"Palette "+(n||v),preset:v=>"Preset "+v};
const ago=t=>t<60?"just now":t<3600?Math.floor(t/60)+" min ago":Math.floor(t/3600)+" h ago";
const TAKES=/^(bri|color|flash|fx|pal|preset)$/,say=(o,v,n)=>!SAY[o]?"Unknown command":v<0&&TAKES.test(o)?"Command that made no sense":SAY[o](v,n);
async function recent(){
 try{const r=await fetch("/charmy/api",{method:"POST",body:new URLSearchParams({do:"log"})});if(!r.ok)return;const rows=await r.json();
  $("log").replaceChildren(...(rows.length?rows:[0]).map(e=>{const li=document.createElement("li");
   li.textContent=e?say(e[1],e[2],e[3])+", "+ago(e[0])+(e[4]?". Refused: "+(REFUSED[e[4]]||e[4])+".":""):"None since the light started.";return li}))}catch{}}
$("recent").ontoggle=()=>{if($("recent").open)recent()};
function wait(){document.addEventListener("visibilitychange",()=>call({do:"status"}),{once:true})}
function show(h,t){$("wait").hidden=true;if($("head").textContent!=h)$("head").textContent=h;$("say").textContent=t||""}
function locked(wrong){drawn="";for(const i of["linking","allow","recent","more","wipe","open-warn"])$(i).hidden=true;$("acts").replaceChildren();$("trouble").textContent="";
 $("pin").hidden=false;show("Enter this light's settings PIN",wrong?"That PIN was not accepted. Wait a few seconds before another try.":"")}
function act(label,what,ask,main){const b=document.createElement("button");b.textContent=label;if(main)b.className="go";
 b.onclick=async()=>{if(ask&&!confirm(ask))return;b.disabled=true;await call({do:what});b.disabled=false};$("acts").append(b)}

function draw(){
 const p=s.phase,c=s.channel;
 $("pin").hidden=true;
 $("linking").hidden=p!="linking";
 const linked=["connected","connecting","off"].includes(p);
 $("allow").hidden=$("recent").hidden=!linked;if(linked&&$("recent").open)recent();$("open-warn").hidden=s.pin;$("wipe").hidden=$("more").hidden=["starting","linking","confirm"].includes(p);
 $("trouble").textContent=TROUBLE[s.trouble]||"";
 ({unlinked:()=>show("Connect this light to Charmy","Your Twitch channel's Charmy can then work with it, as far as you allow."),
 starting:()=>show("Getting a code"),
 linking:()=>{show("Confirm on Charmy","Sign in with Twitch there and check that it shows this code.");$("code").textContent=s.code;if(s.url.startsWith("https://"))$("open").href=s.url},
 confirm:()=>show("Link to "+s.newChannel+"?","Say yes only if this is your channel."),
 connecting:()=>show("Connecting to Charmy","Linked to "+c+"."),
 connected:()=>show("Connected to Charmy","Linked to "+c+"."),
 off:()=>show("Charmy is off","Still linked to "+c+"."),
 refused:()=>show("This light's link has ended","It was removed from "+c+", or linked again from another light. Connect again to use it.")})[p]();
 $("wait").hidden=!["starting","linking","connecting"].includes(p);
 if(drawn!=p){drawn=p;$("acts").replaceChildren();
  if(p=="unlinked"||p=="refused")act("Connect","connect","",1);
  if(p=="starting"||p=="linking")act("Cancel","cancel");
  if(p=="confirm"){act("Yes, link it","keep","",1);act("No","cancel")}
  if(p=="off")act("Turn Charmy on","on","",1);
  if(p=="connected"||p=="connecting")act("Turn Charmy off","off");
  if(linked||p=="refused")act("Disconnect","disconnect","Disconnect this light from "+c+"? This also clears what Charmy may do.")}
 if(!dirty){ROWS.forEach((_,i)=>f["r"+i].checked=s.rows>>i&1);f.max.value=s.max;f.elements.name.placeholder=s.wledName;f.elements.name.value=s.name;maxSay()}
 const v=$("server").elements.server;if(document.activeElement!=v)v.value=s.server;
}
f.onsubmit=async e=>{e.preventDefault();let rows=0;ROWS.forEach((_,i)=>{if(f["r"+i].checked)rows|=1<<i});
 const ok=await call({do:"allow",rows,max:f.max.value,name:f.elements.name.value.trim()});
 if(ok){dirty=false;draw()}$("saved").textContent=ok?"Saved":"Not saved. Try again."};
$("pin").onsubmit=async e=>{e.preventDefault();const v=e.target.pin.value;e.target.pin.value="";await call({do:"pin",pin:v})};
$("server").onsubmit=async e=>{e.preventDefault();const v=e.target.elements.server.value.trim().toLowerCase().replace(/^https:\/\//,"").replace(/\/$/,"");
 document.activeElement.blur();if(!s.channel||confirm("Change the server and end the link to "+s.channel+"?")){if(!await call({do:"server",server:v}))$("trouble").textContent="That is not a server address."}};
$("reset").onclick=async()=>{if(!confirm("Erase everything on this light but its LED setup? This cannot be undone."))return;
 if(!await call({do:"reset"}))return;clearTimeout(timer);
 for(const i of["linking","allow","recent","more","wipe","open-warn"])$(i).hidden=true;$("acts").replaceChildren();$("trouble").textContent="";
 show("Erasing this light","This takes up to a minute. It is done when the Wi-Fi network WLED-AP appears. To set the light up again, join it with the password wled1234.")};
call({do:"status"});
</script>
</body>
</html>
)html";
}  // namespace charmy
