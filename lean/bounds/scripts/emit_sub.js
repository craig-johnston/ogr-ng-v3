// Emit a CLOSED pure shifted subtree below an interior state (g,d,[]) as chunked Lean modules that
// prove  closed : forall g, IsGolombGaps n g -> StateHolds n g d f [] -> span < n+1.. -> False.
// Same per-node proof terms as signed8/trees/shape.js `render` (priced / collision / advance /
// splitGap, 48 duals per chunk, chain imports); gap named: `render` can only start at the root
// orientation step or at 'h' membership leaves, not at a closed interior state.
// usage: node emit_sub.js --emit|--plan <sub json file> <Family>
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs'),path=require('node:path');
const S=path.resolve(__dirname,'..','signed8','trees');
const {state}=require(path.join(S,'check.js'));
const {leaf}=require(path.join(S,'emit.js'));
const vec=a=>'['+a.join(',')+']';
const [mode0,file,fam]=process.argv.slice(2),mode=mode0?.replace(/^--/,'');
assert(['emit','plan'].includes(mode) && file && fam);
const doc=JSON.parse(fs.readFileSync(path.resolve(file),'utf8'));
const {n,T,nodes,root}=doc,L=T+1,c={bank:doc.bank,T};
const modules=[];let code=[],duals=0,bytes=0,visited=0;
function flush(final) {
    const body=[`import ${modules.at(-1)||'SignedFrontier'}`,'','set_option maxRecDepth 120000','set_option maxHeartbeats 16000000',
        `namespace ${fam}`,'open SignedFrontier LeapsInBounds.Proofs.GolombShiftedPolymatroid.Core',
        'open LeapsInBounds.Golomb LeapsInBounds.Proofs.GolombShiftedPolymatroid.Bridge','',...code,
        ...(final?[`theorem closed : ∀ g, IsGolombGaps ${n} g → StateHolds ${n} g ${root.d} ${vec(root.g)} [] →`,
            `    gapSum g 0 ${n-1} < ${L} → False := fun g hg hs short => step0 g hg hs short`,'',
            '#print axioms closed',''] :[]),`end ${fam}`,''].join('\n');
    const mod=`${fam}C${modules.length}`;
    if(mode==='emit') fs.writeFileSync(path.join(__dirname,'formal',mod+'.lean'),body,{flag:'wx'});
    bytes+=Buffer.byteLength(body);modules.push(mod);code=[];duals=0;
}
code.push('abbrev p := decPacked 64 0','def Required (_ : Nat → Nat) : Prop := False','');
function visit(id,g,d,ex) {
    ++visited;
    const s=state(g,d,ex),[tag,j]=nodes[id],heads=`theorem step${id} : Forces ${n} ${L} ${d} ${vec(g)} ${vec(ex)} Required := by`;
    if(tag==='d') {
        const m=leaf(s,c,j).match(/^\(\.dual (\d+) (.*) \[\]\)$/);assert(m);
        code.push(heads,`  refine priced ${m[1]} ${m[2]} ?_`,'  decide +kernel','');++duals;
    } else if(tag==='x') {
        const [a,b]=s.duplicate;assert(a!==null);
        const [l,r]=s.pairs[b];
        code.push(heads,`  refine collision ${s.pairs[a].join(' ')} ${l} ${r} ${s.spans[l][r]} ?_`,'  decide +kernel','');
    } else if(tag==='a') {
        assert(!ex.length);
        visit(j,g,d+1,ex);
        const [a,b]=s.pairs[s.occupied.get(d)];
        code.push(heads,`  refine advance ${a} ${b} ?_ step${j}`,'  decide +kernel','');
    } else {
        assert(tag==='b' && !ex.length && !g.every((v,k)=>v===g.at(-1-k)),'unexportable branch '+id);
        visit(j,g,d+1,[d]);
        let k=j,cs='True.intro';
        for(let r=0;r<n-1;++r) {
            if(!g[r]) {const u=g.slice();u[r]=d;visit(++k,u,d+1,ex);}
            cs=`⟨${cs}, ${g[r]?'True.intro':'step'+k}⟩`;
        }
        code.push(heads,`  refine splitGap ?_ step${j} ${cs}`,'  decide +kernel','');
    }
    if(duals>=48 && id) flush(false);
}
visit(0,root.g,root.d,[]);
flush(true);
console.log(mode,fam,'nodes',visited,'of',nodes.length,'chunks',modules.length,'source bytes',bytes);
