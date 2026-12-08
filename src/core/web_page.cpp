// The editor and library tabs of the drumbox page: style and script. The
// page reads /api/meta once, polls /api/state, and sends each edit to
// /api/op. The norns serves one connection at a time, so every request goes
// through one queue here, and repeated edits of one control are merged.

#include "web_page.h"

extern const char kEditorStyle[] =
    R"CSS(<style>
body{max-width:1100px}
nav{display:flex;gap:4px;margin:14px 0 4px;flex-wrap:wrap}
nav a{padding:7px 14px;border-radius:6px;background:#1c1c1c;color:#aaa;text-decoration:none}
nav a.on{background:#3a3a3a;color:#fff}
section[hidden]{display:none}
#status{color:#888;font-size:13px;margin:4px 0 0;min-height:18px}
.chs{display:grid;grid-template-columns:repeat(auto-fill,minmax(64px,1fr));gap:5px;margin:12px 0}
.chb{background:#1c1c1c;border-radius:6px;padding:6px 4px;text-align:center;cursor:pointer;border:2px solid transparent;
  font-size:12px;line-height:1.3;position:relative;user-select:none}
.chb b{display:block;font-size:15px;color:#fff}.chb.sel{border-color:#fc6}.chb.empty{opacity:.45}
.chb.mu{background:#3a1d1d}.chb.so{background:#1d3a24}
.chb.fo::after{content:"";position:absolute;top:5px;right:6px;width:6px;height:6px;border-radius:3px;background:#8cf}
.panel{background:#161616;border-radius:8px;padding:12px;margin:10px 0}
.ph2{display:flex;gap:10px;align-items:center;flex-wrap:wrap}.ph2 h2{margin:0;flex:0 0 auto}
.ph2 .lab{color:#888;flex:1}
select,input[type=text]{background:#2a2a2a;color:#ddd;border:0;border-radius:5px;padding:5px 8px;font:inherit}
.tg.on{background:#a33;color:#fff}.tg.so.on{background:#2a7a3f}
h3{font-size:13px;color:#aaa;margin:14px 0 6px;letter-spacing:.05em}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(118px,1fr));gap:6px 10px}
.cell{background:#1e1e1e;border-radius:6px;padding:6px 8px}
.cell .t{display:flex;justify-content:space-between;font-size:12px;color:#aaa}
.cell .t b{color:#fff;font-weight:600;font-variant-numeric:tabular-nums}
.cell input{width:100%;margin:4px 0 0;accent-color:#fc6}
.cell.off{visibility:hidden}
.pads{display:grid;grid-template-columns:repeat(8,1fr);gap:5px;margin:8px 0}
.pads button{padding:8px 2px;font-size:12px}.pads button.sel{background:#fc6;color:#111}
table{width:100%;border-collapse:collapse;font-size:14px}
td{padding:4px 6px;border-bottom:1px solid #222}td.n{color:#888;width:30px}td.m{color:#888;width:60px}
td.b{text-align:right;white-space:nowrap}td.b button{padding:3px 8px;margin-left:3px;font-size:13px}
tr.empty td.nm{color:#555}.fac{color:#888;font-size:12px}
.bar{display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin:6px 0}
#toast{position:fixed;left:50%;bottom:24px;transform:translateX(-50%);background:#fc6;color:#111;padding:8px 16px;
  border-radius:20px;font-weight:600;opacity:0;transition:opacity .3s;pointer-events:none}
#toast.show{opacity:1}
.oled{background:#000;border-radius:8px;padding:10px;margin:12px 0 4px;max-width:532px;border:1px solid #2a2a2a}
.oled canvas{display:block;width:100%;aspect-ratio:2/1;image-rendering:pixelated}
</style>)CSS";

extern const char kEditorScript[] =
    R"JS(<script>
const ED={sv:-1,img:null,meta:null,st:null,v:-1,lib:-1,libd:null,ch:0,key:'',busy:{},q:[],running:false,lastPoll:0,
  noticeId:null,target:0,kitFilter:'',online:true};
const el=(t,a,...k)=>{const e=document.createElement(t);for(const x in a||{}){if(x=='class')e.className=a[x];
  else if(x.startsWith('on'))e[x]=a[x];else e.setAttribute(x,a[x])}for(const c of k)if(c!=null)e.append(c);return e};
const g=i=>document.getElementById(i);
function lab(p,v){return p&&p.l?String(p.l[v]):String(v)}
function mach(k){return ED.meta.machines.find(m=>m.k==k)}
function toast(t){const e=g('toast');e.textContent=t;e.classList.add('show');clearTimeout(ED.tt);ED.tt=setTimeout(()=>e.classList.remove('show'),1600)}

// One request at a time. Edits of the same control replace each other.
function op(o,args,key){
  const qs='o='+o+Object.entries(args).map(([k,v])=>'&'+k+'='+encodeURIComponent(v)).join('');
  if(key){const i=ED.q.findIndex(r=>r.key==key);if(i>=0){ED.q[i].qs=qs;return}ED.busy[key]=Date.now()}
  ED.q.push({qs,key,tries:0});pump();
}
async function pump(){
  if(ED.running)return;ED.running=true;
  while(ED.q.length){
    const r=ED.q.shift();
    try{const res=await fetch('/api/op?'+r.qs,{method:'POST'});
      if(res.status==503&&r.tries++<20){ED.q.unshift(r);await new Promise(z=>setTimeout(z,60))}
      else if(!res.ok)toast(await res.text());
      if(r.key)ED.busy[r.key]=Date.now()}
    catch(e){if(r.tries++<5){ED.q.unshift(r);await new Promise(z=>setTimeout(z,200))}}
  }
  ED.running=false;
}
async function poll(){
  if(!ED.running&&!ED.q.length&&(location.hash=='#edit'||location.hash=='#lib'||!location.hash)&&!document.hidden){
    ED.running=true;
    try{const r=await fetch('/api/state?v='+ED.v+'&lib='+ED.lib);
      if(r.status==200){const s=await r.json();ED.v=s.v;if(s.lib){ED.lib=s.lib.v;ED.libd=s.lib;ED.libDirty=true}
        ED.st=s;ED.online=true;render()}
      else if(r.status==204)ED.online=true;
      if((location.hash||'#edit')=='#edit')await screen()}
    catch(e){ED.online=false;status()}
    ED.running=false;if(ED.q.length)pump();
  }
  setTimeout(poll,250);
}
// The norns OLED: 128x64, 16 levels, two pixels a byte after a 4-byte version.
async function screen(){
  const r=await fetch('/api/screen?v='+ED.sv);if(r.status!=200)return;
  const b=new Uint8Array(await r.arrayBuffer());if(b.length<4+4096)return;
  ED.sv=b[0]|b[1]<<8|b[2]<<16|(b[3]<<24>>>0);
  const cv=g('oled'),cx=cv.getContext('2d');if(!ED.img)ED.img=cx.createImageData(128,64);
  const d=ED.img.data;
  for(let i=0;i<8192;i++){const by=b[4+(i>>1)],lv=i&1?by&15:by>>4,v=lv?Math.round(40+215*Math.pow(lv/15,0.8)):0;
    d[i*4]=v;d[i*4+1]=v;d[i*4+2]=v;d[i*4+3]=255}
  cx.putImageData(ED.img,0,0);
}
function status(){
  const s=ED.st;let t=ED.online?'':'Not connected. Retrying... ';
  if(s){t+=s.tempo?(s.tempo/10).toFixed(1)+' BPM':'no clock';t+=' · CPU '+s.cpu+'% · norns shows channel '+(s.focus+1)}
  g('status').textContent=t;
}

// ---- editor
function slider(id,p,v,max,send){
  const vb=el('b',{},lab(p,v));
  const inp=el('input',{type:'range',min:0,max:max,value:v,'data-id':id});
  inp.oninput=()=>{vb.textContent=lab(p,+inp.value);send(+inp.value)};
  return el('div',{class:'cell'+(p&&p.n?'':' off'),'data-id':id},el('div',{class:'t'},el('span',{},p?p.n:''),vb),inp);
}
function grid(title,cells){return [el('h3',{},title),el('div',{class:'grid'},...cells)]}
function build(){
  const s=ED.st,M=ED.meta,c=ED.ch,ch=s.ch[c],m=mach(ch.k)||{k:0,name:'EMPTY',p:[],pages:[]};
  const box=g('edit');box.innerHTML='';
  const bar=el('div',{class:'chs'});
  for(let i=0;i<M.channels;i++)bar.append(el('div',{class:'chb','data-ch':i,onclick:()=>{ED.ch=i;ED.key='';render()}},
    el('b',{},i+1),el('span',{},'')));
  box.append(bar);
  const sel=el('select',{onchange:()=>{const k=+sel.value,old=mach(ch.k);
    if(ch.k&&!confirm('Change channel '+(c+1)+' from '+old.name+' to '+mach(k).name+'? Its sound is replaced.')){sel.value=ch.k;return}
    op('machine',{a:c,b:k})}});
  for(const x of M.machines)sel.append(el('option',{value:x.k},x.name));sel.value=ch.k;
  const mu=el('button',{class:'tg','data-t':'mute',onclick:()=>op('mute',{a:c,c:(ED.st.mute>>c&1)?0:1})},'MUTE');
  const so=el('button',{class:'tg so','data-t':'solo',onclick:()=>op('solo',{a:c,c:(ED.st.solo>>c&1)?0:1})},'SOLO');
  const p=el('div',{class:'panel'},el('div',{class:'ph2'},el('h2',{},'Channel '+(c+1)),sel,el('span',{class:'lab',id:'klab'}),mu,so));
  if(ch.k==10){
    const sp=ch.sp,pad=ch.pads[sp],eng=M.engines[pad[0]];
    const pads=el('div',{class:'pads'});
    for(let i=0;i<16;i++)pads.append(el('button',{class:i==sp?'sel':'',onclick:()=>op('pad',{a:c,b:i})},
      (i+1)+' '+M.engines[ch.pads[i][0]].name));
    const es=el('select',{onchange:()=>op('padengine',{a:c,b:sp,c:+es.value})});
    M.engines.forEach((e,i)=>es.append(el('option',{value:i},e.name)));es.value=pad[0];
    p.append(el('h3',{},'PADS'),pads,el('div',{class:'bar'},el('span',{},'Pad '+(sp+1)+' engine'),es));
    p.append(...grid(eng.name,eng.p.map((q,i)=>slider('pp'+i,q,pad[1+i],127,v=>op('padparam',{a:c,b:sp,d:i,c:v},'pp'+c+'.'+sp+'.'+i)))));
    p.append(...grid('PAD',M.pad.map((q,i)=>slider('pp'+(8+i),q,pad[9+i],127,v=>op('padparam',{a:c,b:sp,d:8+i,c:v},'pp'+c+'.'+sp+'.'+(8+i))))));
  }else if(ch.k){
    for(let pg=0;pg*8<m.p.length;pg++){
      p.append(...grid(m.pages[pg]||'SYN',m.p.slice(pg*8,pg*8+8).map((q,j)=>{const i=pg*8+j;
        return slider('p'+i,q,ch.v[i]||0,127,v=>op('param',{a:c,b:i,c:v},'p'+c+'.'+i))})));
    }
  }
  if(ch.k)p.append(...grid('MIX',M.mix.map(q=>slider('x'+q.s,q,ch.x[q.s],127,v=>op('mix',{a:c,b:q.s,c:v},'x'+c+'.'+q.s)))));
  box.append(p);
  const fx=el('div',{class:'panel'},el('div',{class:'ph2'},el('h2',{},'Master effects')));
  for(const pg of M.fx)fx.append(...grid(pg.name,pg.p.map(q=>slider('f'+q.x,q,s.fx[q.x],q.max,v=>op('fx',{a:q.x,c:v},'f'+q.x)))));
  box.append(fx);
}
function update(){
  const s=ED.st,M=ED.meta,c=ED.ch,ch=s.ch[c],now=Date.now();
  const fresh=k=>!(ED.busy[k]&&now-ED.busy[k]<800);
  document.querySelectorAll('#edit .chb').forEach(b=>{const i=+b.dataset.ch,x=s.ch[i],mm=mach(x.k);
    b.className='chb'+(i==c?' sel':'')+(x.k?'':' empty')+((s.mute>>i&1)?' mu':'')+((s.solo>>i&1)?' so':'')+(i==s.focus?' fo':'');
    b.querySelector('span').textContent=x.k?(x.label||mm.code):'-'});
  const kl=g('klab');if(kl)kl.textContent=ch.label?'kit '+ch.label:'';
  document.querySelectorAll('#edit .tg').forEach(b=>b.classList.toggle('on',!!((b.dataset.t=='mute'?s.mute:s.solo)>>c&1)));
  const put=(id,key,p,v)=>{if(!fresh(key))return;const cell=document.querySelector('#edit .cell[data-id="'+id+'"]');if(!cell)return;
    const inp=cell.querySelector('input');if(+inp.value!=v){inp.value=v;cell.querySelector('b').textContent=lab(p,v)}};
  const m=mach(ch.k);
  if(ch.k==10){const sp=ch.sp,pad=ch.pads[sp],eng=M.engines[pad[0]];
    eng.p.forEach((q,i)=>put('pp'+i,'pp'+c+'.'+sp+'.'+i,q,pad[1+i]));
    M.pad.forEach((q,i)=>put('pp'+(8+i),'pp'+c+'.'+sp+'.'+(8+i),q,pad[9+i]));}
  else if(m)m.p.forEach((q,i)=>put('p'+i,'p'+c+'.'+i,q,ch.v[i]||0));
  if(ch.k)M.mix.forEach(q=>put('x'+q.s,'x'+c+'.'+q.s,q,ch.x[q.s]));
  M.fx.forEach(pg=>pg.p.forEach(q=>put('f'+q.x,'f'+q.x,q,s.fx[q.x])));
}
function render(){
  const s=ED.st;if(!s||!ED.meta)return;status();
  if(ED.noticeId!==null&&s.notice.id!=ED.noticeId&&s.notice.t)toast(s.notice.t);ED.noticeId=s.notice.id;
  const ch=s.ch[ED.ch],key=ED.ch+'/'+ch.k+'/'+(ch.k==10?ch.sp+'/'+ch.pads[ch.sp][0]:'');
  if(key!=ED.key){ED.key=key;build()}
  update();
  if(ED.libDirty||ED.libKey!=ED.target){ED.libDirty=false;ED.libKey=ED.target;buildLib()}
}

// ---- library
function ask(title,def){const n=prompt(title+'\n(A-Z, 0-9, space and -, up to 8 characters)',def||'');
  return n===null?null:n.toUpperCase().replace(/[^A-Z0-9 -]/g,'-').slice(0,8).trim()}
function two(n){return (n<10?'0':'')+n}
function buildLib(){
  const L=ED.libd,M=ED.meta;if(!L)return;const box=g('lib');box.innerHTML='';
  const st=x=>x==2?el('span',{class:'fac'},' built-in'):null;
  // Sets
  const sets=el('table');
  L.sets.forEach(([s,n],i)=>{const slot=i+1;
    sets.append(el('tr',{class:s?'':'empty'},el('td',{class:'n'},two(slot)),el('td',{class:'nm'},s?n:'empty',st(s)),
      el('td',{class:'b'},
        s?el('button',{onclick:()=>op('setload',{a:slot})},'Load'):null,
        el('button',{onclick:()=>{if(s==1&&!confirm('Save over set '+two(slot)+' '+n+'?'))return;
          const nm=ask('Name for set '+two(slot),s?n:'SET '+two(slot));if(nm!==null)op('setsave',{a:slot,n:nm})}},'Save here'),
        s?el('button',{onclick:()=>{const nm=ask('New name for set '+two(slot),n);if(nm!==null)op('setrename',{a:slot,n:nm})}},'Rename'):null,
        s==1?el('button',{onclick:()=>{if(confirm('Clear set '+two(slot)+' '+n+'?'))op('setclear',{a:slot})}},'Clear'):null)))});
  box.append(el('div',{class:'panel'},el('div',{class:'ph2'},el('h2',{},'Sets')),
    el('p',{class:'fac'},'A set is all 15 channels and the master effects. Save here stores the sound playing now.'),sets));
  // Kits
  const tsel=el('select',{onchange:()=>{ED.target=+tsel.value;buildLib()}});
  for(let i=0;i<M.channels;i++){const x=ED.st.ch[i],mm=mach(x.k);tsel.append(el('option',{value:i},'Channel '+(i+1)+' ('+(x.k?mm.name:'empty')+')'))}
  tsel.value=ED.target;
  const filt=el('input',{type:'text',placeholder:'filter',value:ED.kitFilter});
  const kits=el('table');
  const fill=()=>{kits.innerHTML='';const f=ED.kitFilter.toUpperCase(),t=ED.target;
    L.kits.forEach(([s,n,k],i)=>{const slot=i+1,mm=k?mach(k):null,mname=mm?mm.name:(k?'?':'');
      if(f&&!((n+' '+mname+' '+two(slot)).toUpperCase().includes(f)))return;
      kits.append(el('tr',{class:s?'':'empty'},el('td',{class:'n'},two(slot)),el('td',{class:'nm'},s?(n||mname):'empty',st(s)),
        el('td',{class:'m'},mname),
        el('td',{class:'b'},
          s?el('button',{onclick:()=>op('kitload',{a:slot,b:t})},'Load to '+(t+1)):null,
          el('button',{onclick:()=>{if(!ED.st.ch[t].k){toast('Channel '+(t+1)+' is empty');return}
            if(s==1&&!confirm('Save over kit '+two(slot)+' '+n+'?'))return;
            const nm=ask('Name for kit '+two(slot)+' (from channel '+(t+1)+')',s==1?n:'KIT '+two(slot));
            if(nm!==null)op('kitsave',{a:slot,b:t,n:nm})}},'Save '+(t+1)+' here'),
          s?el('button',{onclick:()=>{const nm=ask('New name for kit '+two(slot),n);if(nm!==null)op('kitrename',{a:slot,n:nm})}},'Rename'):null,
          s==1?el('button',{onclick:()=>{if(confirm('Clear kit '+two(slot)+' '+n+'?'))op('kitclear',{a:slot})}},'Clear'):null)))})};
  filt.oninput=()=>{ED.kitFilter=filt.value;fill()};fill();
  box.append(el('div',{class:'panel'},el('div',{class:'ph2'},el('h2',{},'Kits')),
    el('p',{class:'fac'},'A kit is one channel: machine, values and mix. A single drum kit loads onto the selected pad of a DRUMS channel.'),
    el('div',{class:'bar'},el('span',{},'Channel'),tsel,filt),kits));
  // Projects
  const pr=el('table');
  L.proj.forEach(([s,n],i)=>{const slot=i+1;
    const up=el('input',{type:'file',accept:'.bin',style:'display:none',onchange:async()=>{const f=up.files[0];if(!f)return;
      if(s&&!confirm('Replace project '+slot+' '+n+' with '+f.name+'?'))return;
      try{const r=await fetch('/api/proj/'+slot,{method:'PUT',body:f});toast(await r.text())}catch(e){toast('Upload failed')}}});
    pr.append(el('tr',{class:s?'':'empty'},el('td',{class:'n'},slot),el('td',{class:'nm'},s?n:'empty'),
      el('td',{class:'b'},
        s?el('button',{onclick:()=>{if(confirm('Load project '+slot+' '+n+'? It replaces every set and kit on the card and the sound playing now.'))op('projload',{a:slot})}},'Load'):null,
        el('button',{onclick:()=>{if(s&&!confirm('Save over project '+slot+' '+n+'?'))return;
          const nm=ask('Name for project '+slot,s?n:'PROJ '+two(slot));if(nm!==null)op('projsave',{a:slot,n:nm})}},'Save here'),
        s?el('button',{onclick:()=>{const nm=ask('New name for project '+slot,n);if(nm!==null)op('projrename',{a:slot,n:nm})}},'Rename'):null,
        s?el('a',{href:'/api/proj/'+slot,download:''},el('button',{},'Download')):null,
        el('button',{onclick:()=>up.click()},'Upload'),up,
        s?el('button',{onclick:()=>{if(confirm('Clear project '+slot+' '+n+'?'))op('projclear',{a:slot})}},'Clear'):null)))});
  box.append(el('div',{class:'panel'},el('div',{class:'ph2'},el('h2',{},'Projects')),
    el('p',{class:'fac'},'A project is everything: the sound playing now, all sets and all kits. Download keeps a copy on your computer.'),pr));
}

// ---- tabs
function tab(){
  const h=location.hash||'#edit';
  for(const a of document.querySelectorAll('nav a'))a.classList.toggle('on',a.getAttribute('href')==h);
  for(const sec of document.querySelectorAll('main>section'))sec.hidden='#'+sec.id.slice(2)!=h;
}
addEventListener('hashchange',tab);
(async()=>{tab();
  for(;;){try{const r=await fetch('/api/meta');if(r.ok){ED.meta=await r.json();break}}catch(e){}
    await new Promise(z=>setTimeout(z,1000))}
  poll()})();
</script>)JS";
