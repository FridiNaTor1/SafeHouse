// Deterministic toroidal void-and-cluster ranking for the host's tiny dither
// tile. Run with --write to replace the generated block in colour.glsl.
'use strict';
const fs=require('node:fs');
const path=require('node:path');
const assert=require('node:assert/strict');
const size=32,N=size*size;
const density=new Float64Array(N),on=new Uint8Array(N);
const rank=new Uint16Array(N),kernel=[];
for(let y=-7;y<=7;y++) for(let x=-7;x<=7;x++)
  kernel.push([x,y,Math.exp(-(x*x+y*y)/(2*1.55**2))]);
function set(i,v) {
  const delta=v-on[i],x=i%size,y=Math.floor(i/size);
  on[i]=v;
  for(const [dx,dy,w] of kernel)
    density[((y+dy+size)%size)*size+(x+dx+size)%size]+=delta*w;
}
function choose(bit) {
  let best=-1;
  for(let i=0;i<N;i++) if(on[i]===bit && (best===-1 ||
    (bit ? density[i]>density[best]+1e-11 : density[i]<density[best]-1e-11))) best=i;
  return best;
}
const indices=Array.from({length:N},(_,i)=>i);
let seed=19733;
for(let i=N-1;i>0;i--) {
  seed=(Math.imul(seed,1664525)+1013904223)>>>0;
  const j=seed%(i+1);
  [indices[i],indices[j]]=[indices[j],indices[i]];
}
for(const i of indices.slice(0,N/2)) set(i,1);
let iterations=0;
while(iterations++<N*4) {
  const a=choose(1);set(a,0);
  const b=choose(0);
  if(density[b]+1e-10>=density[a]) {set(a,1);break;}
  set(b,1);
}
assert(iterations<N*4);
const base=on.slice();
for(let r=N/2-1;r>=0;r--) {const i=choose(1);rank[i]=r;set(i,0);}
density.fill(0);
for(let i=0;i<N;i++) if(base[i]) set(i,1);
for(let r=N/2;r<N;r++) {const i=choose(0);rank[i]=r;set(i,1);}
assert.equal(new Set(rank).size,N);
const bytes=Uint8Array.from(rank,v=>Math.floor(v/4));
const words=[];
for(let i=0;i<N;i+=4) words.push('0x'+[...bytes.slice(i,i+4)].reverse().map(v=>v.toString(16).padStart(2,'0')).join('')+'u');
const lines=[];
for(let i=0;i<words.length;i+=8) lines.push('    '+words.slice(i,i+8).join(','));
const payload=lines.join(',\n');
const source=path.join(__dirname,'colour.glsl');
if(fs.existsSync(source)) {
  const text=fs.readFileSync(source,'utf8');
  const next=text.replace(/(caneBlueTable\[256\]\s*=\s*uint\[256\]\(\n)[\s\S]*?(\n\);)/,'$1'+payload+'$2');
  assert(next.includes(payload));
  if(process.argv.includes('--write')) fs.writeFileSync(source,next);
  else assert.equal(next,text,'regenerate dither table with --write');
}
// Check the low-frequency power of the thresholded rank sets as well as that
// of the full dither. A uniform random sequence would have a ratio near one.
for(const threshold of [64,128,192,0]) {
  const v=Array.from(bytes,b=>threshold?Number(b<threshold)-threshold/256:(b+.5)/256-.5);
  function band(lo,hi) {
    let count=0,total=0;
    for(let fy=-hi;fy<=hi;fy++) for(let fx=-hi;fx<=hi;fx++) {
      const r=Math.hypot(fx,fy);
      if(r<lo||r>hi) continue;
      let c=0,s=0;
      for(let i=0;i<N;i++) {
        const a=2*Math.PI*(fx*(i%size)+fy*Math.floor(i/size))/size;
        c+=v[i]*Math.cos(a);s+=v[i]*Math.sin(a);
      }
      total+=c*c+s*s;count++;
    }
    return total/count;
  }
  const ratio=band(1,4)/band(11,15);
  assert(ratio<.12,'tile has excessive low-frequency energy');
  console.log({threshold,ratio});
}
