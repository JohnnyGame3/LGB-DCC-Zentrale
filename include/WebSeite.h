#ifndef WEBSEITE_H
#define WEBSEITE_H

#include <Arduino.h>

static const char WEB_SEITE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="apple-mobile-web-app-capable" content="yes"><meta name="apple-mobile-web-app-title" content="DCC">
<title>DCC-Zentrale</title>
<style>
:root{color-scheme:light dark}
body{font-family:-apple-system,sans-serif;margin:0 auto;max-width:520px;padding:max(10px,env(safe-area-inset-top)) 10px 24px;touch-action:manipulation;-webkit-user-select:none;user-select:none}
button,select,input{font:inherit;min-height:46px;border-radius:10px;border:1px solid #8888;background:#8882;color:inherit}
.r{display:flex;gap:8px;margin:8px 0;align-items:center}.r>*{flex:1;min-width:0}
.an{background:#0288d1;color:#fff}.rot{background:#c62828;color:#fff;font-weight:700}
#v{width:100%;height:46px}#anz{font-size:42px;font-weight:700;text-align:center}
#fk{display:grid;grid-template-columns:repeat(3,1fr);gap:6px}#fk button{font-size:14px;overflow:hidden}
#warn{color:#e53935;font-weight:700;text-align:center;min-height:1.3em}
.seite{display:none}.seite.auf{display:block}
dialog{width:min(94vw,480px);box-sizing:border-box;border-radius:12px;border:1px solid #8888;padding:12px}
dialog input,dialog select{width:100%;box-sizing:border-box}
.r .schmal{flex:0 0 68px}.r .x{flex:0 0 46px}
label{display:flex;gap:8px;align-items:center;margin-top:14px}label input{min-height:0;width:22px;height:22px}
</style></head><body>
<div class="r"><button class="rot" id="alle">NOTHALT ALLE</button></div>
<div id="warn"></div>
<div class="r"><button id="tabF" class="an">Fahren</button><button id="tabW">Weichen</button></div>
<div id="fahren" class="seite auf">
<div class="r"><select id="lok"></select><input id="adr" type="number" min="1" max="10239" placeholder="Adresse" inputmode="numeric"></div>
<div id="anz">0</div>
<input id="v" type="range" min="0" max="28" value="0">
<div class="r"><button id="rw">◀ Rückwärts</button><button class="rot" id="stop">STOP</button><button id="vw">Vorwärts ▶</button></div>
<div id="fk"></div>
<div class="r"><button id="mehr">Alle Funktionen F0–F68</button></div>
<div class="r"><button id="neu">+ Neue Lok</button><button id="edit">✎ Lok bearbeiten</button></div>
<label><input type="checkbox" id="funk">Befehle zusätzlich per Funk an eigene Decoder senden</label>
</div>
<div id="weichen" class="seite"><div id="wl"></div><div class="r"><button id="wneu">+ Neue Weiche</button></div></div>
<dialog id="dl">
<b id="dtit"></b>
<div class="r"><input id="dadr" type="number" inputmode="numeric" placeholder="Adresse"></div>
<div class="r"><input id="dname" maxlength="30" placeholder="Name"></div>
<div id="dlok"><div class="r"><select id="dst"><option value="126">126 Fahrstufen</option><option value="28">28 Fahrstufen</option><option value="14">14 Fahrstufen</option></select></div>
<div id="dfk"></div><div class="r"><button id="dfneu">+ Funktion</button></div></div>
<div class="r"><button id="ddel" class="rot">Löschen</button><button id="dab">Abbrechen</button><button id="dok" class="an">Speichern</button></div>
</dialog>
<script>
const $=i=>document.getElementById(i);
let loks=[],adr=0,f='',alle=false,zieht=false,warte=0;
const cmd=(k,v,n)=>fetch(`/c?k=${k}&a=${adr}&v=${v||0}&n=${n||0}`,{method:'POST'}).catch(()=>{});
const lies=k=>{try{return localStorage.getItem(k)}catch(e){return null}};
function knoepfe(){
  const l=loks.find(x=>x.adr==adr);
  const liste=(!alle&&l&&l.f&&l.f.length)?l.f:Array.from({length:alle?69:9},(_, i)=>[i,i?'':'Licht',0]);
  $('fk').textContent='';
  for(const [nr,name,taster] of liste){
    const b=document.createElement('button');
    b.textContent=`F${nr} ${name}`;b.dataset.nr=nr;
    b.onclick=()=>{ if(taster) cmd('press',0,nr); else { const an=f[nr]!=='1'; f=f.slice(0,nr)+(an?'1':'0')+f.slice(+nr+1); cmd('f',an?1:0,nr); b.classList.toggle('an',an); } };
    b.classList.toggle('an',f[nr]==='1');
    $('fk').appendChild(b);
  }
}
function waehle(a){
  adr=a;f='';$('adr').value=a||'';$('lok').value=loks.some(x=>x.adr==a)?a:'';
  try{localStorage.setItem('adr',a)}catch(e){}
  knoepfe();holen();
}
async function holen(){
  if($('weichen').classList.contains('auf'))return holeWeichen();
  try{
    const s=await (await fetch('/s?a='+adr)).json();
    $('warn').textContent=s.kurz?'Kurzschluss am Gleis':'';
    $('funk').checked=s.funk;
    $('v').max=s.st;
    if(!zieht){$('v').value=s.v;$('anz').textContent=s.v}
    $('vw').classList.toggle('an',s.r);$('rw').classList.toggle('an',!s.r);
    f=s.f;for(const b of $('fk').children)b.classList.toggle('an',f[b.dataset.nr]==='1');
  }catch(e){$('warn').textContent='Keine Verbindung zur Zentrale'}
}
$('v').oninput=()=>{zieht=true;$('anz').textContent=$('v').value;if(Date.now()-warte>150){warte=Date.now();cmd('speed',$('v').value)}};
$('v').onchange=()=>{cmd('speed',$('v').value);zieht=false};
$('stop').onclick=()=>{zieht=false;cmd('stop');$('v').value=0;$('anz').textContent=0};
$('alle').onclick=()=>cmd('stopall');
$('vw').onclick=()=>cmd('dir',1).then(holen);
$('rw').onclick=()=>cmd('dir',0).then(holen);
$('funk').onchange=e=>cmd('funk',e.target.checked?1:0);
$('lok').onchange=()=>waehle(+$('lok').value);
$('adr').onchange=()=>waehle(+$('adr').value);
$('mehr').onclick=()=>{alle=!alle;knoepfe()};
async function ladeLoks(){
  try{loks=await (await fetch('/loks')).json()}catch(e){}
  $('lok').textContent='';
  $('lok').appendChild(new Option('Lok wählen',''));
  for(const l of loks)$('lok').appendChild(new Option(`#${l.adr} ${l.name}`,l.adr));
}
async function sende(url,body){
  try{
    const r=await fetch(url,{method:'POST',headers:body?{'Content-Type':'application/json'}:{},body});
    if(!r.ok){alert(await r.text());return false}
    return true;
  }catch(e){alert('Keine Verbindung zur Zentrale');return false}
}
// --- Dialog für Lok und Weiche ---
let art='',alt=null;
function zeile(e){
  const d=document.createElement('div');d.className='r';
  const nr=Object.assign(document.createElement('input'),{type:'number',min:0,max:68,value:e[0],className:'schmal'});
  const nm=Object.assign(document.createElement('input'),{value:e[1],maxLength:23,placeholder:'Name'});
  const ty=document.createElement('select');ty.className='schmal';ty.append(new Option('An/Aus',0),new Option('Taster',1));ty.value=e[2]?1:0;
  const x=Object.assign(document.createElement('button'),{textContent:'✕',className:'x',onclick:()=>d.remove()});
  d.append(nr,nm,ty,x);d.daten={nr,nm,ty,icon:e[3]};$('dfk').appendChild(d);
}
function oeffne(a,o){
  art=a;alt=o;
  $('dtit').textContent=(o?'Bearbeiten: ':'Neue ')+(a==='lok'?'Lok':'Weiche');
  $('dadr').value=o?(o.adr||o.a):'';
  $('dadr').disabled=a==='lok'&&!!o;
  $('dadr').placeholder=a==='lok'?'Adresse 1–10239':'Adresse 1–2044';
  $('dname').value=o?(o.name||o.n):'';
  $('dlok').style.display=a==='lok'?'':'none';
  $('ddel').style.display=o?'':'none';
  $('dfk').textContent='';
  if(a==='lok'){$('dst').value=o&&o.stufen<126?(o.stufen==14?14:28):126;(o?o.f||[]:[[0,'Licht',0]]).forEach(zeile)}
  $('dl').showModal();
}
async function speichern(){
  const a=+$('dadr').value,name=$('dname').value.trim();
  if(art==='weiche'){
    if(await sende(`/w?alt=${alt?alt.a:0}&a=${a||-1}&n=${encodeURIComponent(name||'Weiche '+a)}`)){$('dl').close();holeWeichen()}
    return;
  }
  if(!(a>=1&&a<=10239)){alert('Adresse 1 bis 10239');return}
  if(!alt&&loks.some(l=>l.adr===a)){alert('Adresse ist schon vergeben');return}
  const f=[],da=new Set();
  for(const d of $('dfk').children){
    const {nr,nm,ty,icon}=d.daten,n=parseInt(nr.value,10);
    if(!(n>=0&&n<=68)||da.has(n))continue;
    da.add(n);
    const e=[n,nm.value.trim()||'F'+n,+ty.value];if(icon)e.push(icon);f.push(e);
  }
  f.sort((x,y)=>x[0]-y[0]);
  const lok={...alt,adr:a,name:name||'Lok '+a,stufen:+$('dst').value,f};
  if(await sende('/lok',JSON.stringify(lok))){$('dl').close();await ladeLoks();waehle(a)}
}
async function loeschen(){
  if(!confirm('Wirklich löschen?'))return;
  if(art==='weiche'){if(await sende(`/w?alt=${alt.a}&a=0`)){$('dl').close();holeWeichen()}}
  else if(await sende('/lok/del?a='+alt.adr)){$('dl').close();await ladeLoks();waehle(loks[0]?loks[0].adr:3)}
}
// --- Weichen ---
let wstand='';
async function holeWeichen(){
  let w;
  try{w=await (await fetch('/w')).json();$('warn').textContent=''}
  catch(e){$('warn').textContent='Keine Verbindung zur Zentrale';return}
  const neu=JSON.stringify(w);if(neu===wstand)return;wstand=neu;
  $('wl').textContent='';
  for(const x of w.sort((p,q)=>p.a-q.a)){
    const d=document.createElement('div');d.className='r';
    const t=document.createElement('span');t.textContent=`#${x.a} ${x.n}`;
    const knopf=(text,v)=>Object.assign(document.createElement('button'),{textContent:text,className:x.s===v?'an':'',
      onclick:async()=>{await sende(`/c?k=weiche&a=${x.a}&v=${v}`);setTimeout(holeWeichen,200)}});
    const e=Object.assign(document.createElement('button'),{textContent:'✎',className:'x',onclick:()=>oeffne('weiche',x)});
    d.append(t,knopf('Gerade',1),knopf('Abzweig',0),e);$('wl').appendChild(d);
  }
}
function tab(w){
  $('weichen').classList.toggle('auf',w);$('fahren').classList.toggle('auf',!w);
  $('tabW').classList.toggle('an',w);$('tabF').classList.toggle('an',!w);
  wstand='';holen();
}
$('tabF').onclick=()=>tab(false);
$('tabW').onclick=()=>tab(true);
$('neu').onclick=()=>oeffne('lok',null);
$('edit').onclick=()=>{const l=loks.find(x=>x.adr===adr);if(l)oeffne('lok',l);else alert('Bitte zuerst eine angelegte Lok wählen')};
$('wneu').onclick=()=>oeffne('weiche',null);
$('dfneu').onclick=()=>{let n=0;const b=[...$('dfk').children].map(d=>+d.daten.nr.value);while(b.includes(n)&&n<68)n++;zeile([n,'',0])};
$('dab').onclick=()=>$('dl').close();
$('dok').onclick=speichern;
$('ddel').onclick=loeschen;
(async()=>{
  await ladeLoks();
  waehle(+lies('adr')||(loks[0]?loks[0].adr:3));
  setInterval(holen,1000);
})();
</script></body></html>)HTML";

#endif
