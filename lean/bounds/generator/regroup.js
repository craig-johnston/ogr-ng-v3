// Regroup the theorem blocks emitted by trees/shape.js (via emit_pure.js, kept in
// formal_chain/) into modules that form a dependency DAG instead of a linear import chain.
// Gap named: shape.js cuts chunks in preorder after 48 dual leaves, so chunk k imports chunk k-1
// and nothing can be checked in parallel.  No theorem text is changed: every `theorem stepN`
// block, the shared header lines and the closing `force / lower_if / lower_n` tail are copied
// byte for byte; only the grouping into files and the import lines differ.
//   C0            : `abbrev p`, `def Required`   (imports SignedFrontier)
//   C1..Cu        : independent unit modules, each a union of whole subtrees of <= B dual leaves
//   Cu+1..        : one spine module per height level (non-unit nodes, which are cheap)
//   last          : the tail (force, lower_if, lower_n, #print axioms), imports what it references
// usage: node regroup.js Pure30L631 [B=48]
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs'),path=require('node:path');
const [fam,Bs='48']=process.argv.slice(2),B=+Bs;
const chain=path.join(__dirname,'work','chain'),out=path.join(__dirname,'work','src');
const files=fs.readdirSync(chain).filter(f=>new RegExp(`^${fam}C\\d+\\.lean$`).test(f))
    .sort((a,b)=>+a.match(/C(\d+)\.lean/)[1]-+b.match(/C(\d+)\.lean/)[1]);
const ns=fam,openRe=/^open LeapsInBounds\.Golomb LeapsInBounds\.Proofs\.GolombShiftedPolymatroid\.Bridge\n\n/m;
let baseText='',tail='',blocks=[];
files.forEach((f,i)=>{
    const t=fs.readFileSync(path.join(chain,f),'utf8'),m=openRe.exec(t);
    let code=t.slice(m.index+m[0].length);
    const endLine=`end ${ns}\n`;
    assert(code.endsWith(endLine));code=code.slice(0,-endLine.length);
    const header=t.slice(0,m.index+m[0].length);
    if(i===0) {
        baseText=code.slice(0,code.search(/^theorem step/m));
        code=code.slice(baseText.length);
        assert(/^abbrev p /.test(baseText) && /def Required/.test(baseText));
    }
    if(i===files.length-1) {
        const k=code.indexOf('theorem force');
        tail=code.slice(k);code=code.slice(0,k);
    }
    for(const b of code.split(/(?=^theorem step\d+ )/m).filter(Boolean)) {
        const id=+b.match(/^theorem step(\d+) /)[1];
        blocks.push({id,text:b,refs:[...new Set([...b.slice(b.indexOf(':= by')).matchAll(/\bstep(\d+)\b/g)].map(x=>+x[1]))].filter(x=>x!==id)});
    }
    if(i===0) global.hdr=header;
});
const byId=new Map(blocks.map(b=>[b.id,b]));assert.equal(byId.size,blocks.length);
const tailRefs=[...new Set([...tail.matchAll(/\bstep(\d+)\b/g)].map(x=>+x[1]))];
for(const b of blocks){b.dual=/\n  refine priced /.test(b.text)?1:0;for(const r of b.refs) assert(byId.has(r));}
const w=new Map(),W=id=>{if(!w.has(id)){const b=byId.get(id);w.set(id,b.dual+b.refs.reduce((s,r)=>s+W(r),0));}return w.get(id);};
const sub=id=>[id,...byId.get(id).refs.flatMap(sub)];
// spine nodes: subtree weight > B (all ancestors of unit roots are spine since weight is monotone)
const spine=new Set(blocks.filter(b=>W(b.id)>B).map(b=>b.id));
const unitRoots=[];
const order=new Map(blocks.map((b,i)=>[b.id,i]));
for(const b of blocks) if(spine.has(b.id)) for(const r of b.refs) if(!spine.has(r)) unitRoots.push(r);
for(const r of tailRefs) if(!spine.has(r)) unitRoots.push(r);
unitRoots.sort((a,b)=>order.get(a)-order.get(b));
const bins=[];let cur=null;
for(const r of unitRoots){
    if(!cur||cur.w+W(r)>B){cur={w:0,roots:[]};bins.push(cur);}
    cur.w+=W(r);cur.roots.push(r);
}
const modules=[{name:`${fam}C0`,imports:[],text:null,ids:[]}];
const modOf=new Map(),hd=global.hdr;
const mk=(imports,body)=>{
    const lines=hd.split('\n');
    return imports.map(x=>'import '+x).join('\n')+'\n'+lines.slice(1).join('\n')+body+`end ${ns}\n`;
};
// header from chain C0 starts with one import line; replace it
const base=`${fam}C0`;
const baseImp=hd.match(/^import (.*)\n/)[1];
fs.writeFileSync(path.join(out,base+'.lean'),mk([baseImp],baseText),{flag:'wx'});
const dag={0:[baseImp]},sizes={0:Buffer.byteLength(baseText)},dualsOf={0:0};
let idx=1;
const emitMod=(ids,extra,tailBody='')=>{
    const name=`${fam}C${idx}`;
    ids.sort((a,b)=>order.get(a)-order.get(b));
    const imps=new Set([base]);
    for(const id of ids) for(const r of byId.get(id).refs) if(modOf.has(r)) imps.add(modOf.get(r));
    for(const e of extra) if(modOf.has(e)) imps.add(modOf.get(e));
    const own=new Set(ids.flatMap(()=>[]));
    for(const id of ids) modOf.set(id,name);
    const body=ids.map(id=>byId.get(id).text).join('')+tailBody;
    const list=[...imps].filter(x=>x!==name).sort((a,b)=>+a.match(/C(\d+)$/)[1]-+b.match(/C(\d+)$/)[1]);
    const text=mk(list,body);
    fs.writeFileSync(path.join(out,name+'.lean'),text,{flag:'wx'});
    dag[idx]=list;sizes[idx]=Buffer.byteLength(text);dualsOf[idx]=ids.reduce((s,i)=>s+byId.get(i).dual,0);
    ++idx;
};
for(const bin of bins) emitMod([...new Set(bin.roots.flatMap(sub))],[]);
const nUnits=idx-1;
const height=new Map();
const H=id=>{if(!height.has(id)){const b=byId.get(id);height.set(id,spine.has(id)?1+Math.max(0,...b.refs.map(r=>spine.has(r)?H(r):0)):0);}return height.get(id);};
const levels=new Map();
for(const id of spine) levels.set(H(id),[...(levels.get(H(id))||[]),id]);
for(const h of [...levels.keys()].sort((a,b)=>a-b)) emitMod(levels.get(h),[]);
// every module defining a referenced unit/spine step must exist before the tail
emitMod([],tailRefs,tail);
// completeness: every step block placed exactly once
for(const b of blocks) assert(modOf.has(b.id),'unplaced '+b.id);
fs.writeFileSync(path.join(__dirname,'work',`${fam}.dag.json`),JSON.stringify({dag,sizes,duals:dualsOf}));
const mods=idx;
console.log(fam,'steps',blocks.length,'duals',blocks.reduce((s,b)=>s+b.dual,0),'B',B,'modules',mods,'units',nUnits,
    'spine levels',levels.size,'spine nodes',spine.size,'bytes',Object.values(sizes).reduce((a,b)=>a+b,0));
