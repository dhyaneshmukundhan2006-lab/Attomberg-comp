#pragma once
static const char PAGE_HTML[] PROGMEM = R"TSHTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="theme-color" content="#ffffff">
<title>TargetSweep</title>
<style>
:root{--bg:#ffffff;--wash:#f5f5f5;--card:#ffffff;--border:#e5e5e5;--acc:#FFCC00;--accTint:#fff8d6;--accTxt:#7a6000;--txt:#000000;--dim:#595959;--ok:#1a7f4f;--danger:#c0392b;--shadow:0 2px 12px rgba(0,0,0,.06)}
*{box-sizing:border-box}
html,body{height:100%;margin:0}
body{min-height:100vh;background:var(--bg);color:var(--txt);font:14px/1.4 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;-webkit-font-smoothing:antialiased;font-variant-numeric:tabular-nums}
.wrap{max-width:420px;margin:0 auto;padding:12px 14px 24px}
header{display:flex;align-items:center;justify-content:space-between;gap:10px;margin-bottom:12px}
.brand{display:flex;align-items:center;gap:8px}
.brandLogo{height:26px;width:auto;display:block}
.brandLogo .a{font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;font-weight:800;font-size:17px;fill:#000}
.brandLogo .t{font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;font-weight:700;font-size:18px;fill:#111;letter-spacing:-.3px}
.chip{display:inline-flex;align-items:center;gap:6px;padding:6px 11px;border-radius:999px;font-size:12px;font-weight:700;background:var(--wash);border:1px solid var(--border);color:var(--dim)}
.chip .dot{width:7px;height:7px;border-radius:50%;background:var(--dim)}
.chip.ready{color:var(--ok)}.chip.ready .dot{background:var(--ok)}
.chip.track{color:var(--accTxt)}.chip.track .dot{background:var(--acc)}
.chip.sweep{color:var(--accTxt)}.chip.sweep .dot{background:var(--acc);animation:blink 1.2s infinite}
.chip.start{color:var(--dim)}.chip.start .dot{background:var(--dim);animation:blink 1s infinite}
.chip.fault{color:var(--danger)}.chip.fault .dot{background:var(--danger);animation:blink .6s infinite}
@keyframes blink{50%{opacity:.3}}
.card{background:var(--card);border:1px solid var(--border);border-radius:20px;padding:14px;box-shadow:var(--shadow);margin-bottom:12px}
.card h2{margin:0 0 10px;font-size:13px;font-weight:700;letter-spacing:.3px;text-transform:uppercase;color:var(--dim)}
.arcWrap{position:relative;width:100%;touch-action:none;user-select:none}
canvas.arc{display:block;width:100%;height:auto}
.arcInfo{display:flex;justify-content:space-between;align-items:center;margin-top:6px;font-size:13px;color:var(--dim)}
.arcInfo b{color:var(--txt);font-size:16px}
.arcInfo .mid{text-align:center;flex:1}
.row{display:flex;align-items:center;gap:10px;margin:8px 0}
.row label{font-size:13px;font-weight:600;min-width:92px}
.row .val{min-width:44px;text-align:right;font-size:12px;color:var(--dim)}
input[type=range]{-webkit-appearance:none;appearance:none;flex:1;height:6px;border-radius:999px;background:var(--border);outline:none}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:20px;height:20px;margin-top:-7px;border:0;border-radius:50%;background:var(--acc);box-shadow:0 2px 6px rgba(204,180,0,.35);cursor:pointer}
input[type=range]::-moz-range-thumb{width:20px;height:20px;border:0;border-radius:50%;background:var(--acc);cursor:pointer}
.btn{appearance:none;border:1px solid var(--border);background:var(--card);color:var(--txt);border-radius:12px;padding:10px 14px;font:inherit;font-size:14px;font-weight:600;cursor:pointer;min-height:44px;touch-action:manipulation}
.btn.on{background:var(--acc);color:#000;border-color:var(--acc)}
.btn.ghost{background:var(--wash)}
.zoneRow{background:var(--wash);border:1px solid var(--border);border-radius:14px;padding:10px;margin-bottom:8px}
.zoneRow .head{display:flex;align-items:center;justify-content:space-between;margin-bottom:6px}
.zoneRow .head b{font-size:13px;color:var(--accTxt)}
.zoneRow .head .del{border:none;background:none;color:var(--danger);font-size:18px;cursor:pointer;padding:0 4px}
.zoneRow .span{font-size:12px;color:var(--dim);margin-bottom:6px}
.fanState{font-size:13px;font-weight:700;margin-bottom:8px}
.fanState.run{color:var(--ok)}.fanState.idle{color:var(--dim)}.fanState.arm{color:var(--accTxt)}
.fanRow{display:grid;grid-template-columns:72px 1fr 48px;gap:10px;align-items:center}
details.aim{margin-bottom:12px}
details.aim summary{cursor:pointer;font-size:13px;font-weight:700;color:var(--dim);padding:8px 0;list-style:none}
details.aim summary::-webkit-details-marker{display:none}
.aimGrid{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:8px}
.aimGrid button{min-height:44px}
details.diag summary{cursor:pointer;font-size:12px;color:var(--dim);padding:6px 0;list-style:none}
details.diag summary::-webkit-details-marker{display:none}
.diagGrid{display:grid;grid-template-columns:1fr 1fr;gap:4px 12px;font-size:12px;color:var(--dim)}
.diagGrid b{color:var(--txt)}
</style>
</head>
<body>
<div class="wrap">
<header>
  <div class="brand">
    <img class="brandLogo" src="data:image/png;base64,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" alt="atomberg">
  </div>
  <div class="chip start" id="status"><span class="dot"></span><span id="statusText">Starting up</span></div>
</header>

<div class="card">
  <div class="arcWrap" id="arcWrap">
    <canvas class="arc" id="arc" width="360" height="200"></canvas>
  </div>
  <div class="arcInfo">
    <div><b id="leftVal">-30</b>&deg;</div>
    <div class="mid"><b id="spanVal">60</b>&deg; sweep</div>
    <div><b id="rightVal">30</b>&deg;</div>
  </div>
</div>
<div class="card">
  <h2>Sweep</h2>
  <div class="row">
    <label>Sweep speed</label>
    <input id="sweepSpeed" type="range" min="100" max="1200" step="10" value="600">
    <span class="val" id="sweepSpeedVal">600</span>
  </div>
  <div class="row">
    <label>Zone speed</label>
    <input id="zoneSpeed" type="range" min="10" max="100" step="1" value="35">
    <span class="val" id="zoneSpeedVal">35%</span>
  </div>
  <div style="display:flex;gap:8px;margin-top:8px">
    <button class="btn ghost" id="addZone" style="flex:1">Add zone</button>
  </div>
  <div id="zones" style="margin-top:10px"></div>
  <div style="display:flex;gap:8px;margin-top:8px">
    <button class="btn" id="p1Btn" style="flex:1">p1</button>
    <button class="btn" id="p2Btn" style="flex:1">p2</button>
    <button class="btn" id="p3Btn" style="flex:1">p3</button>
<script>function markPerson(i){["p1Btn","p2Btn","p3Btn"].forEach((id,k)=>document.getElementById(id).classList.toggle("on",k===i));}</script>
  </div>
  <div style="display:flex;gap:8px;margin-top:8px">
    <button class="btn" id="oscToggle" style="flex:1">Oscillation OFF</button>
  </div>
</div>

<script>
  // person selection
  document.getElementById('p1Btn').addEventListener('click', () => {
    fetch('/api/osc?cmd=set&person=0'); markPerson(0);
  });
  document.getElementById('p2Btn').addEventListener('click', () => {
    fetch('/api/osc?cmd=set&person=1'); markPerson(1);
  });
  document.getElementById('p3Btn').addEventListener('click', () => {
    fetch('/api/osc?cmd=set&person=2'); markPerson(2);
  });
</script>

<div class="card">
  <h2>Fan</h2>
  <div class="fanState idle" id="fanState">off</div>
  <div class="fanRow">
    <button class="btn" id="fanToggle">Start</button>
    <input id="fanSlider" type="range" min="0" max="100" step="1" value="25">
    <span class="val" id="fanPct">25%</span>
  </div>
  <div style="font-size:12px;color:var(--dim);margin-top:6px" id="fanUs">1000 us</div>
</div>

<details class="aim">
  <summary>Aim (manual)</summary>
  <div class="aimGrid">
    <button class="btn" id="panLeft">&#9664;</button>
    <button class="btn" id="panStop">Stop</button>
    <button class="btn" id="panRight">&#9654;</button>
    <button class="btn" id="panAuto" style="grid-column:span 2">Auto track</button>
    <button class="btn" id="panZero">Set zero</button>
  </div>
  <div style="font-size:12px;color:var(--dim);margin-top:8px">
    pos <b id="panPos">0</b> &middot; <b id="panSps">0</b> steps/s &middot; <span id="panMode">auto</span>
  </div>
</details>

<div class="card">
  <h2>Target</h2>
  <div id="tgtInfo" style="font-size:14px">No target</div>
</div>

<details class="diag">
  <summary>Diagnostics</summary>
  <div class="diagGrid" id="diag">
    <div>frames <b id="dFrames">0</b></div>
    <div>age <b id="dAge">-</b></div>
    <div>rx <b id="dRx">0</b></div>
    <div>lvl <b id="dLvl">0</b>%</div>
    <div>baud <b id="dBaud">-</b></div>
    <div>pin <b id="dPin">-</b></div>
    <div>phase <b id="dPhase">-</b></div>
    <div>bad <b id="dBad">0</b></div>
    <div>uptime <b id="dUp">-</b></div>
    <div>net <b id="dNet">-</b></div>
    <div>pos <b id="dPos">0</b></div>
  </div>
</details>
</div>

<script>
(() => {
"use strict";
const state = { ms:0, age:999999, frames:0, bad:0, count:0, rx:0, lvl:0, baud:0, pin:-1, phase:"", mode:"", ip:"", targets:[], pan:{p:0,d:0,s:0,m:"auto"}, fan:{on:0,t:25,p:0,us:1000,arm:0}, osc:{on:1,l:-30,r:30,s:600,z:[],active:0} };

const statusEl=document.getElementById("status");
const statusText=document.getElementById("statusText");
const arc=document.getElementById("arc");
const ctx=arc.getContext("2d");
const arcWrap=document.getElementById("arcWrap");
const leftVal=document.getElementById("leftVal");
const rightVal=document.getElementById("rightVal");
const spanVal=document.getElementById("spanVal");
const zonesHost=document.getElementById("zones");
const addZoneBtn=document.getElementById("addZone");
const oscToggle=document.getElementById("oscToggle");
const sweepSpeed=document.getElementById("sweepSpeed");
const sweepSpeedVal=document.getElementById("sweepSpeedVal");
const zoneSpeed=document.getElementById("zoneSpeed");
const zoneSpeedVal=document.getElementById("zoneSpeedVal");
const fanState=document.getElementById("fanState");
const fanToggle=document.getElementById("fanToggle");
const fanSlider=document.getElementById("fanSlider");
const fanPct=document.getElementById("fanPct");
const fanUs=document.getElementById("fanUs");
const panPos=document.getElementById("panPos");
const panSps=document.getElementById("panSps");
const panMode=document.getElementById("panMode");
const panAuto=document.getElementById("panAuto");
const tgtInfo=document.getElementById("tgtInfo");

let oscEnabled=true, oscLeft=-30, oscRight=30, oscSpeed=600, oscZones=[];
let zoneSpeedDefault=35, oscTimer=null, fanDragging=false, fanTimer=null;
let drag=null, needleDeg=0;

let W=360,H=200,R=150,cx=180,cy=170;
function resizeArc(){
  const r=arcWrap.getBoundingClientRect();
  W=Math.max(r.width,200);
  const dpr=Math.min(window.devicePixelRatio||1,2);
  R=W/2-18; H=Math.round(R+50);
  arc.width=Math.round(W*dpr); arc.height=Math.round(H*dpr);
  arc.style.height=H+"px";
  ctx.setTransform(dpr,0,0,dpr,0,0);
  cx=W/2; cy=H-10;
}
if(window.ResizeObserver) new ResizeObserver(resizeArc).observe(arcWrap);
window.addEventListener("resize",resizeArc); resizeArc();

function degToPoint(deg){const rad=deg*Math.PI/180;return {x:cx+R*Math.sin(rad),y:cy-R*Math.cos(rad)};}
function pointToDeg(x,y){const dx=x-cx,dy=cy-y;return Math.atan2(dx,dy)*180/Math.PI;}
function dist(a,b){return Math.hypot(a.x-b.x,a.y-b.y);}

function onPointerDown(e){
  const rect=arc.getBoundingClientRect();
  const sx=(e.clientX-rect.left)*(W/rect.width);
  const sy=(e.clientY-rect.top)*(H/rect.height);
  const leftPt=degToPoint(oscLeft);
  if(dist({x:sx,y:sy},leftPt)<22){drag={type:"limit",which:"left"};e.preventDefault();arc.setPointerCapture(e.pointerId);return;}
  const rightPt=degToPoint(oscRight);
  if(dist({x:sx,y:sy},rightPt)<22){drag={type:"limit",which:"right"};e.preventDefault();arc.setPointerCapture(e.pointerId);return;}
  for(let i=0;i<oscZones.length;i++){
    const z=oscZones[i];
    const aPt=degToPoint(z.a), bPt=degToPoint(z.b);
    if(dist({x:sx,y:sy},aPt)<18){drag={type:"zone",index:i,edge:"a"};e.preventDefault();arc.setPointerCapture(e.pointerId);return;}
    if(dist({x:sx,y:sy},bPt)<18){drag={type:"zone",index:i,edge:"b"};e.preventDefault();arc.setPointerCapture(e.pointerId);return;}
  }
}
function onPointerMove(e){
  if(!drag) return;
  const rect=arc.getBoundingClientRect();
  const sx=(e.clientX-rect.left)*(W/rect.width);
  const sy=(e.clientY-rect.top)*(H/rect.height);
  let deg=pointToDeg(sx,sy);
  deg=Math.max(-75,Math.min(75,deg));
  if(drag.type==="limit"){
    if(drag.which==="left"){oscLeft=Math.min(deg,oscRight-15);if(oscLeft<-75)oscLeft=-75;}
    else {oscRight=Math.max(deg,oscLeft+15);if(oscRight>75)oscRight=75;}
  } else {
    const z=oscZones[drag.index];
    if(drag.edge==="a"){let na=Math.min(deg,z.b-5);na=Math.max(oscLeft,na);z.a=na;}
    else {let nb=Math.max(deg,z.a+5);nb=Math.min(oscRight,nb);z.b=nb;}
    oscZones.sort((u,v)=>u.a-v.a);
    for(let i=1;i<oscZones.length;i++){
      if(oscZones[i].a<oscZones[i-1].b){oscZones[i].a=oscZones[i-1].b;if(oscZones[i].b-oscZones[i].a<5)oscZones[i].b=oscZones[i].a+5;}
    }
  }
  updateArcUI(); scheduleOscSend();
}
function onPointerUp(){drag=null;}
arc.addEventListener("pointerdown",onPointerDown);
window.addEventListener("pointermove",onPointerMove);
window.addEventListener("pointerup",onPointerUp);
window.addEventListener("pointercancel",onPointerUp);

function scheduleOscSend(){clearTimeout(oscTimer);oscTimer=setTimeout(sendOsc,120);}
async function sendOsc(){
  let url="/api/osc?cmd=set&left="+oscLeft.toFixed(0)+"&right="+oscRight.toFixed(0)+"&speed="+oscSpeed;
  if(oscZones.length>0){const z=oscZones[0];url+="&z1a="+z.a.toFixed(0)+"&z1b="+z.b.toFixed(0)+"&z1p="+z.p;}
  else url+="&z1a=&z1b=&z1p=";
  if(oscZones.length>1){const z=oscZones[1];url+="&z2a="+z.a.toFixed(0)+"&z2b="+z.b.toFixed(0)+"&z2p="+z.p;}
  else url+="&z2a=&z2b=&z2p=";
  try{await fetch(url,{cache:"no-store"});}catch(e){}
}

function updateArcUI(){
  leftVal.textContent=Math.round(oscLeft);
  rightVal.textContent=Math.round(oscRight);
  spanVal.textContent=Math.round(oscRight-oscLeft);
  zonesHost.innerHTML="";
  oscZones.forEach((z,i)=>{
    const row=document.createElement("div"); row.className="zoneRow";
    row.innerHTML="<div class='head'><b>Zone "+(i+1)+"</b><button class='del' data-i='"+i+"'>&times;</button></div>"+
      "<div class='span'>"+Math.round(z.a)+"&deg; to "+Math.round(z.b)+"&deg; - "+z.p+"% speed</div>"+
      "<div class='row'><label>Speed</label><input type='range' min='10' max='100' step='1' value='"+z.p+"' data-i='"+i+"'><span class='val'>"+z.p+"%</span></div>";
    zonesHost.appendChild(row);
  });
  zonesHost.querySelectorAll(".del").forEach(b=>{
    b.onclick=()=>{const i=+b.dataset.i;oscZones.splice(i,1);updateArcUI();sendOsc();};
  });
  zonesHost.querySelectorAll("input[type=range]").forEach(inp=>{
    inp.oninput=()=>{
      const i=+inp.dataset.i; oscZones[i].p=+inp.value;
      const span=inp.parentElement.querySelector(".val"); if(span) span.textContent=inp.value+"%";
      const sp=inp.parentElement.parentElement.querySelector(".span");
      if(sp) sp.textContent=Math.round(oscZones[i].a)+"\u00b0 to "+Math.round(oscZones[i].b)+"\u00b0 - "+oscZones[i].p+"% speed";
      scheduleOscSend();
    };
  });
  addZoneBtn.disabled=oscZones.length>=2;
}

addZoneBtn.onclick=()=>{
  if(oscZones.length>=2) return;
  const mid=(oscLeft+oscRight)/2;
  let a=mid-7.5, b=mid+7.5;
  if(a<oscLeft){a=oscLeft;b=a+15;}
  if(b>oscRight){b=oscRight;a=b-15;}
  oscZones.push({a:a,b:b,p:zoneSpeedDefault});
  updateArcUI(); sendOsc();
};

function drawArc(needle){
  ctx.clearRect(0,0,W,H);
  ctx.fillStyle="#f5f5f5"; ctx.fillRect(0,0,W,H);
  ctx.beginPath();
  for(let d=-75;d<=75;d+=1){const pt=degToPoint(d); if(d===-75) ctx.moveTo(pt.x,pt.y); else ctx.lineTo(pt.x,pt.y);}
  ctx.strokeStyle="#e5e5e5"; ctx.lineWidth=8; ctx.lineCap="round"; ctx.stroke();
  ctx.beginPath();
  for(let d=oscLeft;d<=oscRight;d+=1){const pt=degToPoint(d); if(d===Math.round(oscLeft)) ctx.moveTo(pt.x,pt.y); else ctx.lineTo(pt.x,pt.y);}
  ctx.strokeStyle="rgba(204,180,0,.25)"; ctx.lineWidth=8; ctx.stroke();
  oscZones.forEach(z=>{
    ctx.beginPath();
    for(let d=z.a;d<=z.b;d+=1){const pt=degToPoint(d); if(d===Math.round(z.a)) ctx.moveTo(pt.x,pt.y); else ctx.lineTo(pt.x,pt.y);}
    ctx.strokeStyle="rgba(204,180,0,.55)"; ctx.lineWidth=10; ctx.stroke();
  });
  ctx.fillStyle="#595959"; ctx.font="10px system-ui"; ctx.textAlign="center";
  for(let d=-75;d<=75;d+=15){
    const pt=degToPoint(d);
    const pt2={x:cx+(R-12)*Math.sin(d*Math.PI/180),y:cy-(R-12)*Math.cos(d*Math.PI/180)};
    ctx.beginPath(); ctx.moveTo(pt.x,pt.y); ctx.lineTo(pt2.x,pt2.y);
    ctx.strokeStyle="#d1d5db"; ctx.lineWidth=1; ctx.stroke();
    if(d%30===0) ctx.fillText(d+"",pt.x, pt.y-14>10?pt.y-14:pt.y+14);
  }
  function drawHandle(deg,label){
    const pt=degToPoint(deg);
    ctx.beginPath(); ctx.arc(pt.x,pt.y,9,0,Math.PI*2);
    ctx.fillStyle="#fff"; ctx.fill();
    ctx.strokeStyle="#c99700"; ctx.lineWidth=3; ctx.stroke();
    ctx.fillStyle="#000000"; ctx.font="bold 11px system-ui"; ctx.textAlign="center";
    ctx.fillText(label,pt.x,pt.y-16);
  }
  drawHandle(oscLeft, Math.round(oscLeft)+"\u00b0");
  drawHandle(oscRight, Math.round(oscRight)+"\u00b0");
  oscZones.forEach(z=>{
    [z.a,z.b].forEach(deg=>{
      const pt=degToPoint(deg);
      ctx.beginPath(); ctx.arc(pt.x,pt.y,6,0,Math.PI*2);
      ctx.fillStyle="#c99700"; ctx.fill();
    });
  });
  const clamped=Math.max(-75,Math.min(75,needle==null?0:needle));
  const npt=degToPoint(clamped);
  ctx.beginPath(); ctx.arc(npt.x,npt.y,6,0,Math.PI*2);
  ctx.fillStyle="#000000"; ctx.fill();
  ctx.strokeStyle="#c99700"; ctx.lineWidth=2; ctx.stroke();
}
function render(){drawArc(needleDeg);requestAnimationFrame(render);}
requestAnimationFrame(render);

function setStatus(cls,label){statusEl.className="chip "+cls; statusText.textContent=label;}

function ingest(j){
  Object.assign(state,{ms:j.ms,age:j.age,frames:j.frames,bad:j.bad,count:j.count,rx:j.rx||0,lvl:j.lvl||0,baud:j.baud||0,pin:j.pin===undefined?-1:j.pin,phase:j.phase||"",mode:j.mode||"",ip:j.ip||"",targets:j.targets||[]});
  state.pan=j.pan||state.pan; if(j.fan) state.fan=j.fan; if(j.osc) state.osc=j.osc;
  if(!drag && j.osc){
    oscEnabled=!!j.osc.on; oscLeft=j.osc.l; oscRight=j.osc.r; oscSpeed=j.osc.s;
    oscZones=(j.osc.z||[]).map(z=>({a:z.a,b:z.b,p:z.p}));
    sweepSpeed.value=oscSpeed; sweepSpeedVal.textContent=oscSpeed;
    oscToggle.textContent=oscEnabled?"Oscillation ON":"Oscillation OFF";
    oscToggle.classList.toggle("on",oscEnabled);
    updateArcUI();
  }
  if(j.person!==undefined) markPerson(j.person);
  if(state.pan && state.pan.g!==undefined) needleDeg=state.pan.g;
  const f=state.fan;
  if(!fanDragging) fanSlider.value=(f.t===undefined?0:f.t);
  fanPct.textContent=(f.t===undefined?0:f.t)+"%";
  fanToggle.textContent=f.on?"Stop":"Start";
  fanToggle.classList.toggle("on",!!f.on);
  if(!f.arm){fanState.textContent="arming";fanState.className="fanState arm";}
  else if(f.on){fanState.textContent=(f.p!==f.t)?"spinning up":"running";fanState.className="fanState run";}
  else {fanState.textContent="off";fanState.className="fanState idle";}
  fanUs.textContent=(f.us||1000)+" us";
  panPos.textContent=(state.pan.p||0)+" \u00b7 "+(state.pan.g===undefined?"":state.pan.g+"\u00b0");
  panSps.textContent=(state.pan.s||0);
  panMode.textContent=(state.pan.m==="auto")?"auto":"manual";
  panAuto.classList.toggle("on",state.pan.m==="auto");
  const t0=(state.targets||[]).find(x=>x&&x.v);
  if(t0){const dist=Math.hypot(t0.x,t0.y)/1000;const ang=Math.atan2(t0.x,t0.y)*180/Math.PI;const side=ang>0?"right":"left";const nm=t0.n?(t0.n+" \u00b7 "):"";tgtInfo.textContent=nm+dist.toFixed(1)+" m ahead, "+Math.abs(ang).toFixed(0)+"\u00b0 "+side;}
  else tgtInfo.textContent="No target";
  const age=state.age;
  if(state.frames===0) setStatus("start","Starting up");
  else if(age<600){ if(state.osc&&state.osc.active) setStatus("sweep","Sweeping"); else if((state.targets||[]).some(x=>x&&x.v)) setStatus("track","Tracking you"); else setStatus("ready","Ready");}
  else if(age<2000) setStatus("start","Starting up");
  else setStatus("fault","Sensor not found");
  document.getElementById("dFrames").textContent=state.frames;
  document.getElementById("dAge").textContent=state.frames===0?"-":(age<1000?age+" ms":(age/1000).toFixed(1)+" s");
  document.getElementById("dRx").textContent=state.rx;
  document.getElementById("dLvl").textContent=state.lvl;
  document.getElementById("dBaud").textContent=state.baud||"-";
  document.getElementById("dPin").textContent=state.pin;
  document.getElementById("dPhase").textContent=state.phase;
  document.getElementById("dBad").textContent=state.bad;
  document.getElementById("dUp").textContent=Math.floor(state.ms/1000)+"s";
  document.getElementById("dNet").textContent=(state.mode?state.mode+" ":"")+(state.ip||"");
  document.getElementById("dPos").textContent=(state.pan.p||0);
}

async function poll(){
  const ctrl=new AbortController(); const t=setTimeout(()=>ctrl.abort(),1500);
  try{const res=await fetch("/api",{cache:"no-store",signal:ctrl.signal}); if(!res.ok) throw new Error("HTTP "+res.status); ingest(await res.json());}
  catch(e){state.age=999999;}
  finally{clearTimeout(t); setTimeout(poll,100);}
}

async function panCmd(cmd){try{await fetch("/api/pan?cmd="+encodeURIComponent(cmd),{cache:"no-store"});}catch(e){}}
function bindPan(btn,cmd){
  let timer=null,holding=false,stopT=null;
  btn.addEventListener("pointerdown",e=>{
    e.preventDefault(); btn.setPointerCapture(e.pointerId);
    holding=false; clearTimeout(stopT);
    timer=setTimeout(()=>{holding=true;panCmd(cmd);},220);
  });
  const release=()=>{
    clearTimeout(timer);
    if(holding){holding=false;panCmd("stop");}
    else {panCmd(cmd);clearTimeout(stopT);stopT=setTimeout(()=>panCmd("stop"),350);}
  };
  btn.addEventListener("pointerup",e=>{e.preventDefault();release();});
  btn.addEventListener("pointercancel",release);
}
bindPan(document.getElementById("panLeft"),"left");
bindPan(document.getElementById("panRight"),"right");
document.getElementById("panStop").onclick=()=>panCmd("stop");
document.getElementById("panZero").onclick=()=>panCmd("zero");
panAuto.onclick=()=>panCmd("auto");

async function fanCmd(cmd,pct){
  let url="/api/fan?cmd="+encodeURIComponent(cmd);
  if(pct!==undefined) url+="&pct="+Math.round(pct);
  try{const res=await fetch(url,{cache:"no-store"}); if(res.ok) state.fan=await res.json();}catch(e){}
}
fanSlider.addEventListener("input",()=>{
  const v=+fanSlider.value; fanPct.textContent=v+"%";
  clearTimeout(fanTimer); fanTimer=setTimeout(()=>fanCmd(v>0?"set":"off",v),90);
});
fanSlider.addEventListener("pointerdown",()=>{fanDragging=true;});
window.addEventListener("pointerup",()=>{fanDragging=false;});
window.addEventListener("pointercancel",()=>{fanDragging=false;});
fanToggle.onclick=()=>{
  const running=!!(state.fan&&state.fan.on);
  fanCmd(running?"off":"on", running?undefined:+fanSlider.value);
};

sweepSpeed.addEventListener("input",()=>{oscSpeed=+sweepSpeed.value; sweepSpeedVal.textContent=oscSpeed; scheduleOscSend();});
zoneSpeed.addEventListener("input",()=>{zoneSpeedDefault=+zoneSpeed.value; zoneSpeedVal.textContent=zoneSpeedDefault+"%";});
oscToggle.onclick=()=>{
  oscEnabled=!oscEnabled;
  oscToggle.textContent=oscEnabled?"Oscillation ON":"Oscillation OFF";
  oscToggle.classList.toggle("on",oscEnabled);
  fetch("/api/osc?cmd="+(oscEnabled?"on":"off"),{cache:"no-store"}).catch(()=>{});
};

updateArcUI();
poll();
})();
</script>
</body>
</html>
)TSHTML";
