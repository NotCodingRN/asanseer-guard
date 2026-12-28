const fs=require('fs'),out=process.argv[2];
const R=y=>y<=26?String.fromCharCode(64+y):String.fromCharCode(38+y).repeat(2), H=([x,y])=>R(y)+x;
const C={V:'#d32f2f',G:'#222',S:'#f9a825',D:'#1565c0',T:'#2e7d32',X:'#8e24aa',F:'#d81b60',B:'#00838f',P:'#ef6c00'};
const mods=[
 {n:'BMP180',b:[2.4,4.6,9.6,10.4],f:'#1565c0',cols:[[9,6,['VCC','GND','SCL','SDA'],'r']]},
 {n:'MPU-6050',b:[2.4,14.4,9.6,22.6],f:'#1565c0',cols:[[9,15,['VCC','GND','SCL','SDA','XDA','XCL','AD0','INT'],'r']]},
 {n:'STM32',b:[19.5,2.8,26.5,24.4],f:'#263238',cols:[[20,4,'B12 B13 B14 B15 A8 A9 A10 A11 A12 A15 B3 B4 B5 B6 B7 B8 B9 5V G 3V3'.split(' '),'l'],[26,4,'5V G 3V3 B10 B2 B1 B0 A7 A6 A5 A4 A3 A2 A1 A0 R C15 C14 C13 VB'.split(' '),'r']]},
 {n:'SIM800L',b:[39.5,1.8,47.6,11],f:'#c62828',cols:[[40,4,['ANT','VCC','RST','RXD','TXD','GND'],'l'],[47,4,['','','','','',''],'r']]},
 {n:'ESP32',b:[37.5,12.6,48.6,32.6],f:'#37474f',cols:[[38,16,'EN VP VN D34 D35 D32 D33 D25 D26 D27 D14 D12 D13 GND VIN'.split(' '),'l'],[48,16,Array(14).fill('').concat('3V3'),'r']]}];
const pin={}; for(const m of mods) m.cols.forEach(([x,y,ns],k)=>ns.forEach((n,i)=>pin[`${m.n}.${n||'nc'+k+i}${m.n=='STM32'&&k?"'":''}`]=[x,y+i]));
Object.assign(pin,{'BTN.a':[30,7],'BTN.b':[33,7],'BTN.c':[30,9],'BTN.d':[33,9],'CAP.+':[38,3],'CAP.-':[36,3],'BAT.+':[38,1],'BAT.-':[36,1],'R1K.a':[36,13],'R1K.b':[36,17],'R10K.a':[34,8],'R10K.b':[34,12]});
const W=[
 ['F','STM32 5V','ESP32 VIN',[19,21],[17,21],[17,30],[37,30]],
 ['G','STM32 G','ESP32 GND',[19,22],[19,29],[37,29]],
 ['G','STM32 G','MPU GND',[18,22],[14,22],[14,16],[13,16]],
 ['V','STM32 3V3','MPU VCC',[18,23],[15,23],[15,15],[14,15]],
 ['S','STM32 B6','MPU SCL',[19,17],[12,17]],
 ['D','STM32 B7','MPU SDA',[19,18],[11,18]],
 ['V','BMP180 VCC','MPU VCC',[13,6],[13,15]],
 ['G','BMP180 GND','MPU GND',[12,7],[12,16]],
 ['S','BMP180 SCL','MPU SCL',[11,8],[11,17]],
 ['D','BMP180 SDA','MPU SDA',[10,9],[10,18]],
 ['G','STM32 G','STM32 B0',[27,5],[27,10]],
 ['G','STM32 G','button',[28,5],[34,5],[34,7]],
 ['X','STM32 A3','ESP32 D33',[27,15],[30,15],[30,22],[35,22]],
 ['T','STM32 A2','ESP32 D32',[27,16],[33,16],[33,21],[35,21]],
 ['X','SIM RXD','resistors',[39,7],[36,7],[36,11]],
 ['T','SIM TXD','ESP32 D26',[39,8],[37,8],[37,24]],
 ['X','1 kΩ','ESP32 D27',[36,18],[36,25]],
 ['G','button GND','SIM GND',[35,7],[35,9],[39,9]]];
const TR=[ // solder joints on the back
 ['F',[20,21],[19,21]],['G',[20,22],[18,22]],['V',[20,23],[18,23]],['S',[20,17],[19,17]],['D',[20,18],[19,18]],
 ['V',[9,15],[14,15]],['G',[9,16],[13,16]],['S',[9,17],[12,17]],['D',[9,18],[11,18]],
 ['V',[9,6],[13,6]],['G',[9,7],[12,7]],['S',[9,8],[11,8]],['D',[9,9],[10,9]],
 ['G',[26,5],[28,5]],['G',[26,10],[27,10]],['B',[26,9],[30,9]],['G',[33,7],[35,7]],['G',[34,7],[34,8]],
 ['X',[26,15],[27,15]],['T',[26,16],[27,16]],['T',[35,21],[38,21]],['X',[35,22],[38,22]],['T',[37,24],[38,24]],['X',[36,25],[38,25]],
 ['G',[37,29],[38,29]],['F',[37,30],[38,30]],['X',[39,7],[40,7]],['T',[39,8],[40,8]],['G',[39,9],[40,9]],
 ['X',[36,11],[36,13]],['X',[34,12],[36,12]],['X',[36,17],[36,18]],
 ['P',[38,1],[38,5],[40,5]],['G',[36,1],[36,5],[35,5],[35,7]]];
// ---- checks ----
const pts=p=>{const o=[p[0]];for(let i=1;i<p.length;i++){let[x,y]=p[i-1];const[a,b]=p[i];if(x!=a&&y!=b)throw'diagonal '+p;while(x!=a||y!=b){x+=Math.sign(a-x);y+=Math.sign(b-y);o.push([x,y])}}return o};
const par={},find=k=>par[k]===undefined||par[k]==k?k:find(par[k]),uni=(a,b)=>{par[find(a)]=find(b)},K=String,err=[];
TR.forEach(t=>{const p=pts(t.slice(1));p.forEach(q=>uni(K(q),K(p[0])))});
W.forEach(w=>uni(K(w[3]),K(w[w.length-1])));
const legs={}; const leg=(q,n)=>{if(legs[K(q)])err.push(`hole ${H(q)} used by ${legs[K(q)]} and ${n}`);legs[K(q)]=n};
for(const n in pin)leg(pin[n],n); W.forEach((w,i)=>{leg(w[3],'W'+(i+1));leg(w[w.length-1],'W'+(i+1))});
W.forEach((w,i)=>pts(w.slice(3)).slice(1,-1).forEach(q=>{if(legs[K(q)])err.push(`W${i+1} runs over ${H(q)} (${legs[K(q)]})`)}));
W.forEach((w,i)=>pts(w.slice(3)).forEach(q=>W.forEach((v,j)=>{if(j>i){const a=pts(w.slice(3)).map(K),b=pts(v.slice(3)).map(K);for(let k=1;k<a.length;k++)for(let l=1;l<b.length;l++)if([a[k-1],a[k]].sort().join()==[b[l-1],b[l]].sort().join())err.push(`W${i+1} overlaps W${j+1}`)}})));
const want=[['STM32.5V','ESP32.VIN'],['STM32.G','ESP32.GND','MPU-6050.GND','BMP180.GND'],["STM32.G'","STM32.B0'",'BTN.b','SIM800L.GND','CAP.-','BAT.-','R10K.a'],['STM32.3V3','MPU-6050.VCC','BMP180.VCC'],['STM32.B6','MPU-6050.SCL','BMP180.SCL'],['STM32.B7','MPU-6050.SDA','BMP180.SDA'],["STM32.B1'",'BTN.c'],["STM32.A3'",'ESP32.D33'],["STM32.A2'",'ESP32.D32'],['SIM800L.TXD','ESP32.D26'],['SIM800L.RXD','R1K.a','R10K.b'],['R1K.b','ESP32.D27'],['SIM800L.VCC','CAP.+','BAT.+']];
const got={};for(const n in pin){(got[find(K(pin[n]))]??=[]).push(n)}
const norm=a=>a.map(g=>[...g].sort().join(' ')).sort(), g=norm(Object.values(got).filter(x=>x.length>1)), w0=norm(want);
if(g.join('|')!=w0.join('|'))err.push('NETS DIFFER\n got '+g.join('\n     ')+'\n want '+w0.join('\n     '));
for(const t of TR)for(const q of pts(t.slice(1)))if(q[0]<1||q[0]>54||q[1]<1||q[1]>32)err.push('off board');
console.log(err.length?[...new Set(err)].join('\n'):`OK: ${W.length} wires, ${TR.length} joints, ${g.length} nets match`);
// ---- drawing ----
const P=20,X0=34,Y0=24;
function draw(back){
 const X=x=>X0+(back?55-x:x)*P,Y=y=>Y0+y*P,t=(x,y,s,o={})=>`<text x="${x}" y="${y}" font-size="${o.s||11}" text-anchor="${o.a||'middle'}" fill="${o.f||'#111'}" font-weight="${o.w||400}">${s}</text>`;
 let s=`<rect x="${X0+8}" y="${Y0+8}" width="${54*P+4}" height="${32*P+4}" rx="5" fill="${back?'#efe3c8':'#e9f1e4'}" stroke="#888"/>`;
 for(let x=1;x<=54;x++){for(let y=1;y<=32;y++)s+=`<circle cx="${X(x)}" cy="${Y(y)}" r="${back?4:2.6}" fill="${back?'#cfa15a':'#a9b5a3'}"/>`+(back?`<circle cx="${X(x)}" cy="${Y(y)}" r="1.5" fill="#fff"/>`:'');if(x==1||x%2==0)s+=t(X(x),Y0+3,x,{s:10,f:'#444'})+t(X(x),Y(33)+7,x,{s:10,f:'#444'})}
 for(let y=1;y<=32;y++)s+=t(X0-4,Y(y)+4,R(y),{f:'#444'})+t(X0+55*P+8,Y(y)+4,R(y),{f:'#444'});
 const path=p=>p.map((q,i)=>(i?'L':'M')+X(q[0])+' '+Y(q[1])).join(''),dot=(q,c,r=5)=>`<circle cx="${X(q[0])}" cy="${Y(q[1])}" r="${r}" fill="${c}" stroke="#fff"/>`;
 if(back){
  TR.forEach(([c,...p])=>{s+=`<path d="${path(p)}" fill="none" stroke="${C[c]}" stroke-width="9" stroke-linejoin="round" stroke-linecap="round"/>`});
  const on=new Set(TR.flatMap(r=>pts(r.slice(1)).map(K)));
  for(const n in pin)s+=on.has(K(pin[n]))?dot(pin[n],'#fff',3.5):`<circle cx="${X(pin[n][0])}" cy="${Y(pin[n][1])}" r="4.5" fill="#777"/>`;
  W.forEach(w=>[w[3],w[w.length-1]].forEach(q=>s+=dot(q,'#ffeb3b',3.5)));
  mods.forEach(m=>{const[a,b,c,d]=m.b;s+=`<rect x="${Math.min(X(a),X(c))}" y="${Y(b)}" width="${(c-a)*P}" height="${(d-b)*P}" fill="none" stroke="#555" stroke-dasharray="5 4"/>`+t((X(a)+X(c))/2,Y((b+d)/2),m.n,{s:15,w:700,f:'#555'})});
  s+=t(X(37),Y(3)+4,'cap',{s:10});
 }else{
  mods.forEach(m=>{const[a,b,c,d]=m.b;s+=`<rect x="${X(a)}" y="${Y(b)}" width="${(c-a)*P}" height="${(d-b)*P}" rx="4" fill="${m.f}"/>`;
   m.cols.forEach(([x,y,ns,side])=>ns.forEach((n,i)=>{const us=n&&Object.keys(pin).some(k=>pin[k][0]==x&&pin[k][1]==y+i&&want.flat().includes(k));s+=`<circle cx="${X(x)}" cy="${Y(y+i)}" r="4.5" fill="${us?'#ffeb3b':'#b39b5a'}"/>`+(n?t(X(x)+(side=='l'?8:-8),Y(y+i)+4,n,{a:side=='l'?'start':'end',f:us?'#ffeb3b':'#b0bec5',w:us?700:400}):'')}));
   s+=t(X((a+c)/2)-(m.cols.length==1?14:0),Y(m.n=='ESP32'?20:m.n=='STM32'?13.6:(b+d)/2)+5,m.n=='MPU-6050'?'MPU':m.n,{s:m.n=='BMP180'?13:15,f:'#fff',w:700})});
  s+=`<rect x="${X(41)}" y="${Y(31)}" width="${4*P}" height="${2*P}" fill="#cfd8dc"/>`+t(X(43),Y(32)+3,'USB',{w:700})+`<rect x="${X(22)}" y="${Y(1.8)}" width="${2*P}" height="${2*P}" fill="#cfd8dc"/>`+t(X(23),Y(2.9),'USB',{s:10,w:700})+t(X(43),Y(14),'antenna end',{f:'#cfd8dc'})+t(X(23),Y(26),'ST-Link pins',{s:10})+t(X(23),Y(26.7),'keep free',{s:10});
  s+=`<rect x="${X(29.6)}" y="${Y(6.6)}" width="${3.8*P}" height="${2.8*P}" rx="4" fill="#546e7a"/><circle cx="${X(31.5)}" cy="${Y(8)}" r="15" fill="#d32f2f"/>`+t(X(31.5),Y(8)+4,'SOS',{f:'#fff',w:700});
  ['a','b','c','d'].forEach(k=>s+=dot(pin['BTN.'+k],'#ffeb3b',4));
  W.forEach(([c,,,...p])=>{s+=`<path d="${path(p)}" fill="none" stroke="#fff" stroke-width="7"/><path d="${path(p)}" fill="none" stroke="${C[c]}" stroke-width="4.5"/>`});
  W.forEach(([c,,,...p])=>s+=dot(p[0],C[c])+dot(p[p.length-1],C[c]));
  const res=(a,b,n,tx,ty,an)=>`<path d="${path([a,b])}" stroke="#777" stroke-width="2"/><rect x="${X(a[0])-6}" y="${Y(a[1]+.9)}" width="12" height="${(b[1]-a[1]-1.8)*P}" rx="4" fill="#d7b98e" stroke="#6d4c41"/>`+dot(a,'#6d4c41',4)+dot(b,'#6d4c41',4)+t(X(tx),Y(ty),n,{w:700,a:an});
  s+=res([34,8],[34,12],'10 kΩ',33.4,11.3,'end')+res([36,13],[36,17],'1 kΩ',35.4,15.2,'end');
  s+=`<circle cx="${X(37)}" cy="${Y(3)}" r="30" fill="#0d47a1" fill-opacity=".88"/>`+t(X(37),Y(2.2),'1000µF',{s:10,f:'#fff',w:700})+dot(pin['CAP.+'],C.P)+dot(pin['CAP.-'],C.G)+t(X(38),Y(4),'+',{s:14,f:'#fff',w:700})+t(X(36),Y(4),'−',{s:14,f:'#fff',w:700});
  s+=dot(pin['BAT.+'],C.P,6)+dot(pin['BAT.-'],C.G,6)+t(X(35.4),Y(1)+4,'battery −',{a:'end',w:700})+t(X(38.6),Y(1)+4,'+ battery',{a:'start',w:700,f:C.P});
  W.forEach(([c,,,...p],i)=>{let L=0,b;for(let k=1;k<p.length;k++){const l=Math.abs(p[k][0]-p[k-1][0])+Math.abs(p[k][1]-p[k-1][1]);if(l>L){L=l;b=k}}
   const f={5:.35,3:.3,14:.3,15:.7,18:.3}[i+1]||.5,q=[p[b-1][0]+(p[b][0]-p[b-1][0])*f,p[b-1][1]+(p[b][1]-p[b-1][1])*f];s+=`<circle cx="${X(q[0])}" cy="${Y(q[1])}" r="8.5" fill="#fff" stroke="${C[c]}" stroke-width="2"/>`+t(X(q[0]),Y(q[1])+4,i+1,{w:700})});
 }
 return `<svg viewBox="0 0 ${X0+56*P+10} ${Y0+34*P+4}">${s}</svg>`;
}
const len=p=>pts(p).length-1, tb=(h,r)=>`<table><tr>${h.map(x=>`<th>${x}</th>`).join('')}</tr>${r.join('')}</table>`,sw=c=>`<i style="background:${C[c]}"></i>`;
const wr=W.map(([c,a,b,...p],i)=>`<tr><td>${sw(c)}${i+1}</td><td>${a} → ${b}</td><td><b>${p.map((q,k)=>k&&k<p.length-1?`<span>${H(q)}</span>`:H(q)).join(' → ')}</b></td><td>${len(p)}</td></tr>`);
const jr=TR.map(([c,...p])=>`<tr><td>${sw(c)}<b>${p.map(H).join(' → ')}</b></td></tr>`), h3=Math.ceil(jr.length/3);
const top=draw(0),css=`@page{size:A4 landscape;margin:8mm}*{box-sizing:border-box}body{font:9.5pt/1.3 Arial;margin:0;color:#111}section{break-after:page}section:last-child{break-after:auto}h1{font-size:14pt;margin:0 0 2pt}h2{font-size:11pt;margin:6pt 0 2pt}p{margin:2pt 0}svg{width:100%;max-height:172mm;display:block}svg text{font-family:Arial}table{border-collapse:collapse;width:100%;font-size:8pt}td,th{border:.5pt solid #999;padding:1.2pt 3pt;text-align:left}th{background:#eee}i{display:inline-block;width:8pt;height:8pt;border-radius:50%;margin-right:3pt}td span{color:#777;font-weight:400}.g{display:grid;grid-template-columns:105mm 1fr;gap:6mm}.j{display:grid;grid-template-columns:repeat(3,1fr);gap:2mm}li{margin:1.5pt 0}ol,ul{margin:2pt 0;padding-left:14pt}`;
fs.writeFileSync(out+'/v.html',`<!doctype html><meta charset=utf-8><style>${css}</style>
<section><h1>1. Top side: parts and flat wires</h1><p>Rows go A to Z, then AA to FF (your second A to F). Each numbered wire goes through the two holes with dots. Bends touch no hole.</p>${top}</section>
<section><h1>2. Back side: solder joints (mirrored, as you see it when you flip the board)</h1><p>Each coloured bar joins those pads with solder and a piece of bare wire. White = part pin, yellow = wire end, grey = solder the pin only. Different colours must never touch.</p>${draw(1)}</section>
<section><h1>3. Lists</h1><div class=g><div><h2>Wires on top (grey = bend, no hole)</h2>${tb(['No.','Connects','Holes','Length'],wr)}</div><div><h2>Joints on the back (join every pad along the line)</h2><div class=j>${[0,1,2].map(k=>tb(['Pads'],jr.slice(k*h3,(k+1)*h3))).join('')}</div>
<h2>Order</h2><ol><li>Dry-fit all parts. Use female headers for the modules. If your sensors' pins are in another order, stop: joints must follow the printed names.</li><li>The ESP32's right header may land one hole closer (column 47). That is fine, nothing connects to it.</li><li>Button: check with the beep test that G33 and I30 beep only while it is pressed.</li><li>Solder flat wires, then resistors, headers, button. Solder the capacitor and battery wires last.</li><li>Capacitor: striped leg in C36. Skip it if you don't have one.</li></ol>
<h2>Beep test before power</h2><ul><li>Must not beep: 5V to GND, 3V3 to GND, battery + to GND, 5V to 3V3, battery + to 3V3.</li><li>Must beep: ESP32 GND to SIM GND with the STM32 plugged in (its two G pins join the two halves).</li><li>SIM battery: 3.7 to 4.4 V only. ESP32 3V3 stays empty. Take the ST-Link's 3.3 V wire off.</li></ul><h2>Door units (two, no board needed)</h2><p>Door contact: one wire to ESP32 D27, the other to GND.</p></div></div></section>`);
fs.writeFileSync(out+'/top.html',`<!doctype html><meta charset=utf-8><style>body{margin:0;background:#fff}svg{width:1170px;display:block}svg text{font-family:Arial}</style>${top}`);
fs.writeFileSync(out+'/back.html',`<!doctype html><meta charset=utf-8><style>body{margin:0;background:#fff}svg{width:1170px;display:block}svg text{font-family:Arial}</style>${draw(1)}`);
