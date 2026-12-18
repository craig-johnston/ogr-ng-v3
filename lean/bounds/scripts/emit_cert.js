// Export a complete discovery tree as chunked Lean modules in the UPSTREAM CertTree format
// (checkTreeNode / lowerBound_of_checkTree, the route used for Signed21L288), for trees that the
// Forces exporter signed8/trees/shape.js cannot express: branches below an omitted label (ex != [])
// and symmetric non-root branches (`.branch true ...`).  No new soundness lemma: the proof is
// `lowerBound_of_checkTree` plus one `checkTreeNode` kernel check per node, exactly as emit.js does.
// Per-node terms (leaf, pack, state) are the ones of signed8/trees/emit.js and check.js.
//
// Layout (same idea as regroup.js): C0 = `abbrev p`; unit modules = whole subtrees of <= B dual
// leaves (adjacent small subtrees share a module); spine modules per height level; last module =
// `lower_n`.  Writes formal/<Family>C<i>.lean and <Family>.dag.json for run_dag.js.
// usage: node --max-old-space-size=12000 emit_cert.js --emit|--plan <tree.json> [B=48]
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs'),path=require('node:path');
const S=path.resolve(__dirname,'..','signed8','trees');
const {read,replay,state}=require(path.join(S,'check.js'));
const {leaf}=require(path.join(S,'emit.js'));
const args=process.argv.slice(2),LEM=args.includes('--lemma-spine'),pos=args.filter(a=>!a.startsWith('--lemma'));
const [modeArg,file,Bs='48']=pos,B=+Bs;
const mode=modeArg.replace(/^--/,'');
assert(['emit','plan'].includes(mode)&&file);
const doc=JSON.parse(read(file));
assert(replay(doc,false,null,()=>{}).complete,'tree does not replay');
const {n,T,nodes}=doc,L=T+1,fam=`Pure${n}L${L}`,c={bank:doc.bank,T};
const list=a=>'['+a.join(',')+']';
const info=new Array(nodes.length);
function go(id,g,d,ex) {
    const s=state(g,d,ex),[tag,r]=nodes[id];
    const me={id,tag,g,d,ex,kids:[],code:'',dual:0,w:0,miss:null,ch:[],adv:null};
    info[id]=me;
    const kid=(i,u,e)=>{go(i,u,d+1,e);me.kids.push(i);return 't'+i;};
    if(tag==='d') {me.code=leaf(s,c,r);me.dual=1;}
    else if(tag==='x') {
        const [u,v]=s.duplicate,p=s.pairs[v].join(' ');
        me.code=u===null?`(.conflictEx ${p})`:`(.conflictDup ${s.pairs[u].join(' ')} ${p})`;
    } else if(tag==='a') {me.code=`(.advance ${s.pairs[s.occupied.get(d)].join(' ')} ${kid(r,g,ex)})`;me.adv=r;}
    else {
        assert.equal(tag,'b');
        const sym=g.every((v,i)=>v===g.at(-1-i)),miss=kid(r,g,[d,...ex]),ch=[];me.miss=r;
        for(let i=0;i<n-1;++i) if(!g[i]&&(!sym||i*2<=n-2)) {
            const G=g.slice();G[i]=d;
            {const cid=r+1+ch.length;ch.push(`(${i},${kid(cid,G,ex)})`);me.ch.push(cid);}
        }
        me.code=`(.branch ${sym} ${miss} ${list(ch)})`;
    }
    me.w=me.dual+me.kids.reduce((z,k)=>z+info[k].w,0);
    return me;
}
go(0,Array(n-1).fill(0),1,[]);
assert(info.every(Boolean)&&info.length===nodes.length);
function lemmaBlock(x) {
    const head=`checkTreeNode ${n} ${L} ${x.d} ${list(x.g)} ${list(x.ex)} [] t${x.id} = true`;
    const o=[`def t${x.id} : CertTree := ${x.code}`];
    if(x.tag==='a') o.push(`theorem t${x.id}_ok : ${head} :=`,`  CertHelpers.adv_ok (by decide +kernel) t${x.adv}_ok`,'');
    else {
        let gc='CertHelpers.gc_nil';
        for(let k=x.ch.length-1;k>=0;--k) gc=`(CertHelpers.gc_cons (by decide +kernel) t${x.ch[k]}_ok ${gc})`;
        o.push(`theorem t${x.id}_ok : ${head} :=`,`  CertHelpers.branch_ok (by decide +kernel) t${x.miss}_ok`,`    ${gc}`,'');
    }
    return o.join(String.fromCharCode(10));
}
function block(x) {
    if(LEM&&spine.has(x.id)) return lemmaBlock(x);
    const head=`checkTreeNode ${n} ${L} ${x.d} ${list(x.g)} ${list(x.ex)} [] t${x.id} = true`;
    const o=[`def t${x.id} : CertTree := ${x.code}`,`theorem t${x.id}_ok : ${head} := by`];
    if(x.kids.length) o.push(`  dsimp only [t${x.id}, checkTreeNode, checkTreeNode.checkGapChildren, fgSet]`,
        `  rw ${list(x.kids.map(k=>`t${k}_ok`))}`);
    o.push('  decide +kernel','');
    return o.join('\n');
}
const spine=new Set(info.filter(x=>x.w>B).map(x=>x.id));
const sub=id=>[id,...info[id].kids.flatMap(sub)];
const unitRoots=[];
for(const x of info) if(spine.has(x.id)) for(const k of x.kids) if(!spine.has(k)) unitRoots.push(k);
if(!spine.has(0)) unitRoots.push(0);
unitRoots.sort((a,b)=>a-b);
const bins=[];let cur=null;
for(const r of unitRoots){
    if(!cur||cur.w+info[r].w>B){cur={w:0,roots:[]};bins.push(cur);}
    cur.w+=info[r].w;cur.roots.push(r);
}
const hdrOf=imps=>[...imps.map(m=>'import '+m),'','set_option maxRecDepth 120000','set_option maxHeartbeats 16000000','',
    `namespace ${fam}`,'open LeapsInBounds.Proofs.GolombShiftedPolymatroid.Core',
    'open LeapsInBounds.Proofs.GolombShiftedPolymatroid.Bridge','open LeapsInBounds.Golomb',''].join('\n');
const modOf=new Map(),dag={},sizes={},duals={};
let idx=0,bytes=0;
const emit=(ids,tailText='',isSpine=false)=>{
    ids.sort((a,b)=>b-a);
    const name=`${fam}C${idx}`,imps=new Set([idx?`${fam}C0`:'LeapsInBounds.Proofs.GolombShiftedPolymatroid.Bridge']);
    for(const id of ids) for(const k of info[id].kids) if(modOf.has(k)&&modOf.get(k)!==name) imps.add(modOf.get(k));
    for(const id of ids) modOf.set(id,name);
    if(LEM&&isSpine) imps.add('CertHelpers');
    const text=hdrOf([...imps].sort((a,b)=>(+(a.match(/C(\d+)$/)?.[1]??-1))-(+(b.match(/C(\d+)$/)?.[1]??-1))))+
        (idx?'':'abbrev p := decPacked 64 0\n\n')+ids.map(id=>block(info[id])).join('')+tailText+`end ${fam}\n`;
    if(mode==='emit'&&(!LEM||isSpine)) fs.writeFileSync(path.join(__dirname,'formal',name+'.lean'),text,{flag:LEM?'w':'wx'});
    dag[idx]=[...imps];sizes[idx]=Buffer.byteLength(text);duals[idx]=ids.reduce((z,i)=>z+info[i].dual,0);bytes+=sizes[idx];
    ++idx;
};
emit([]);
for(const b of bins) emit([...new Set(b.roots.flatMap(sub))]);
const nUnits=idx-1;
const height=new Map(),H=id=>{if(!height.has(id)) height.set(id,spine.has(id)?1+Math.max(0,...info[id].kids.map(k=>spine.has(k)?H(k):0)):0);return height.get(id);};
const levels=new Map();
for(const id of spine) levels.set(H(id),[...(levels.get(H(id))||[]),id]);
for(const h of [...levels.keys()].sort((a,b)=>a-b)) emit(levels.get(h),'',true);
if(!spine.has(0)) assert.equal(info[0].w<=B,true);
const tail=`theorem lower_${n} : LowerBound ${n} ${L} := by
  refine lowerBound_of_checkTree (root := t0) (subLbs := []) (by decide) ?_ ?_
  · intro _ _ _ _; exact Nat.zero_le _
  · unfold checkTree; simpa [fgInit] using t0_ok

#print axioms lower_${n}
`;
emit([],tail,true);
// the tail needs t0's module
const last=idx-1;dag[last]=[...new Set([...dag[last],modOf.get(0)])];
if(mode==='emit') {
    const p=path.join(__dirname,'formal',`${fam}C${last}.lean`);
    let t=fs.readFileSync(p,'utf8');
    const need=dag[last].filter(m=>!t.includes('import '+m));
    if(need.length) fs.writeFileSync(p,need.map(m=>'import '+m+'\n').join('')+t);
}
assert([...info].every(x=>modOf.has(x.id)),'unplaced node');
fs.writeFileSync(path.join(__dirname,`${fam}.dag.json`),JSON.stringify({dag,sizes,duals}));
console.log(mode,fam,'nodes',nodes.length,'duals',info.reduce((z,x)=>z+x.dual,0),'B',B,'modules',idx,'units',nUnits,
    'spine nodes',spine.size,'bytes',bytes,'bytes/node',(bytes/nodes.length).toFixed(0));
