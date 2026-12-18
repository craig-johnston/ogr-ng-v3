// Export necessary shapes, compulsory-label ranges or complete pure
// trees. No program outside Lean supplies any premise of `force`.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const {read,replay}=require('./check.js');
const {leaf}=require('./emit.js');
const {prefix}=require('./check-join.js');
const {cases}=require('./top.js');

const vec=a=>'['+a.join(',')+']';
function render(doc,out,{name,allowed,cut,range,mode,tail}) {
    const {n,T}=doc,L=T+1,full=!allowed && !range;
    const base=tail?`Exact${n}T${T}`:range?'SignedOmission':'SignedFrontier';
    let visited=0;
    const modules=[];
    let code=[],duals=0,bytes=0;
    function flush(final) {
        const mod=`${name}C${modules.length}`;
        const body=[`import ${modules.at(-1)||base}`,'',
            'set_option maxRecDepth 120000','set_option maxHeartbeats 16000000',
            `namespace ${name}`,'open SignedFrontier LeapsInBounds.Proofs.GolombShiftedPolymatroid.Core',
            'open LeapsInBounds.Golomb LeapsInBounds.Proofs.GolombShiftedPolymatroid.Bridge','',
            ...code,`end ${name}`,''].join('\n');
        const dest=path.join(__dirname,'formal',mod+'.lean');
        if(mode==='emit') fs.writeFileSync(dest,body,{flag:'wx'});
        if(mode==='check') assert(fs.readFileSync(dest,'utf8')===body,mod);
        bytes+=Buffer.byteLength(body);
        modules.push(mod);
        if(final) console.log(mode,name,'nodes',visited,'chunks',modules.length,'source bytes',bytes);
        code=[];duals=0;
    }
    function price(s,j,lo,hi) {
        const state=range?{...s,occupied:new Map(s.occupied).set(hi,null)}:s;
        const m=leaf(state,doc,j).match(/^\(\.dual (\d+) (.*) \[\]\)$/);
        assert(m);
        const args=m[1]+' '+m[2];
        if(range) code.push(`  refine SignedOmission.pricedRange (lo := ${lo}) (hi := ${hi}) ${args} (by decide) ?_ ?_`,
            '  all_goals decide +kernel','');
        else code.push(`  refine priced ${args} ?_`,'  decide +kernel','');
        ++duals;
    }
    code.push('abbrev p := decPacked 64 0');
    if(full) code.push('def Required (_ : Nat → Nat) : Prop := False','');
    else if(range) {
        const {first,last}=range;
        code.push(`abbrev Required := SignedOmission.Need ${n} ${first+1} ${last}`,'',
            `theorem initial : Forces ${n} ${L} 1 (fgInit ${n-1}) [] (SignedOmission.Need ${n} 1 ${first}) := by`);
        price(out[0].s,0,1,first);
    } else if(allowed.length===1)
        code.push(`def Required (g : Nat → Nat) : Prop := StateHolds ${n} g ${cut} ${allowed[0]} []`,'');
    else code.push(`def shapes : List (List Nat) := ${vec(allowed)}`,
        `def Required (g : Nat → Nat) : Prop := ∃ f ∈ shapes, StateHolds ${n} g ${cut} f []`,'');
    function visit(id) {
        ++visited;
        const {s,v:[tag,j]}=out[id];
        const {g,d,absent}=s;
        const prop=`Forces ${n} ${L} ${d} ${vec(g)} ${vec(absent)} Required`;
        const heads=`theorem step${id} : ${prop} := by`;
        if(tag===(range?'m':'d')) {
            code.push(heads);
            if(range) price(s,j,range.first+1,range.last);
            else price(s,j);
        } else if(tag==='h') {
            code.push(heads,'  intro g _ hs _',allowed.length===1?'  exact hs':
                `  exact ⟨${vec(g)}, by decide +kernel, hs⟩`,'');
        } else if(tag==='x') {
            const [a,b]=s.duplicate;
            assert(a!==null);
            const [l,r]=s.pairs[b];
            code.push(heads,`  refine collision ${s.pairs[a].join(' ')} ${l} ${r} ${s.spans[l][r]} ?_`,
                '  decide +kernel','');
        } else if(tag==='a') {
            visit(j);
            const [a,b]=s.pairs[s.occupied.get(d)];
            code.push(heads,`  refine advance ${a} ${b} ?_ step${j}`,'  decide +kernel','');
        } else {
            assert(tag==='b' && !absent.length && out[j].v[0]===(range?'m':'d'));
            assert(id===0 || !g.every((v,k)=>v===g.at(-1-k)));
            visit(j);
            let k=j,cs='True.intro';
            for(let r=0;r<(id?n-1:Math.floor(n/2));++r) {
                if(!g[r]) visit(++k);
                cs=`⟨${cs}, ${g[r]?'True.intro':'step'+k}⟩`;
            }
            if(id) code.push(heads,`  refine splitGap ?_ step${j} ${cs}`,'  decide +kernel','');
            else code.push(`theorem force : ∀ g, IsGolombGaps ${n} g → gapSum g 0 ${n-1} < ${L} →`,
                `    Required g ∨ Required (revG ${n} g) := by`,
                `  refine orient (n := ${n}) (L := ${L}) (P := Required) ?_ step${j} ${cs}`,
                '  decide +kernel','');
            if(!id && range) code.push(`theorem required : ∀ g, IsGolombGaps ${n} g → gapSum g 0 ${n-1} < ${L} →`,
                `    SignedOmission.Need ${n} 1 ${range.last} g := by`,
                '  intro g hg h','  exact SignedOmission.through hg h initial (force g hg h)','',
                '#print axioms required','');
            if(!id && !range) code.push(`theorem lower_if (last : ∀ g, IsGolombGaps ${n} g → Required g → ${L} ≤ gapSum g 0 ${n-1}) :`,
                `    LowerBound ${n} ${L} := by`,
                `  refine lowerBound_of_golombGapLowerBound (n := ${n}) (L := ${L}) (by decide) ?_`,
                '  intro g hg',`  by_cases h : ${L} ≤ gapSum g 0 ${n-1}`,'  · exact h',
                '  · rcases force g hg (Nat.lt_of_not_le h) with a | a',
                '    · exact last g hg a',`    · have b := last _ (isGolombGaps_revG hg) a`,
                `      rw [gapSum_revG g 0 ${n-1} (by decide)] at b`,'      exact b','',
                '#print axioms force','#print axioms lower_if','');
            if(!id && full) code.push(`theorem lower_${n} : LowerBound ${n} ${L} :=`,
                '  lower_if (fun _ _ impossible => False.elim impossible)','',`#print axioms lower_${n}`,'');
        }
        if(duals>=48 && id) flush(false);
    }
    if(!tail) visit(0);
    else {
        const {roots,shape,last}=tail;
        roots.forEach(visit);
        code.push(`theorem narrow {g : Nat → Nat} (hg : IsGolombGaps ${n} g)`,
            `    (short : gapSum g 0 ${n-1} < ${L}) (hs : ${shape}.Required g) : Required g := by`,
            '  obtain ⟨f, hf, hs⟩ := hs',
            `  simp only [${shape}.shapes, List.mem_cons, List.not_mem_nil, or_false] at hf`,
            '  rcases hf with '+roots.map(()=>'rfl').join(' | '),
            ...roots.map(id=>`  · exact step${id} g hg hs short`),'',
            `theorem force (g : Nat → Nat) (hg : IsGolombGaps ${n} g) (short : gapSum g 0 ${n-1} < ${L}) :`,
            `    Required g ∨ Required (revG ${n} g) := by`,
            `  rcases ${shape}.force g hg short with a | a`,
            '  · exact Or.inl (narrow hg short a)',
            '  · refine Or.inr (narrow (isGolombGaps_revG hg) ?_ a)',
            `    rw [gapSum_revG g 0 ${n-1} (by decide)]`,'    exact short','',
            `def Pending : Prop := ∀ g, IsGolombGaps ${n} g → gapSum g 0 ${n-1} = ${T} →`,
            `  Required g → SignedOmission.Need ${n} 1 ${last} g → False`,'',
            `theorem lower_if (close : Pending) : LowerBound ${n} ${L} := by`,
            `  apply ${base}.lower_if`,'  intro g hg heq hs need',
            '  exact close g hg heq (narrow hg (by rw [heq]; decide) hs) need','',
            '#print axioms narrow','#print axioms force','#print axioms lower_if','');
    }
    flush(true);
}
// Import only the continuations below a proved shape list. The two
// residual shapes get membership proofs; no open leaf is exported.
function residual(n,mode) {
    const {T,shape,last,states}=[...cases()].find(c=>c.n===n);
    const cut=states[0].d,keep=n===20?[1,11]:[1,5];
    const doc=JSON.parse(read(`shift-${n}-${T}-40000-45.json`));
    assert(doc.n===n && doc.T===T);
    const roots=states.map(()=>null),out=[];
    replay(doc,true,null,(id,s,v)=>{
        out[id]={s,v};
        if(s.d!==cut || s.absent.length) return;
        const k=states.findIndex(a=>String(a.g)===String(s.g));
        if(k<0) return;
        assert.equal(roots[k],null);
        roots[k]=id;
        if(keep.includes(k)) out[id].v=['h'];
    });
    assert(roots.every(id=>id>0));
    const allowed=keep.map(i=>vec(states[i].g));
    render(doc,out,{name:`Tail${n}T${T}`,allowed,cut,mode,tail:{roots,shape,last}});
}
function generate(key,mode) {
    if(/^tail-(20|24)$/.test(key)) return residual(Number(key.slice(5)),mode);
    const out=[],observe=(id,s,v)=>out[id]={s,v};
    if(key.startsWith('shift-')) {
        const doc=JSON.parse(read(key));
        assert(replay(doc,false,null,observe).complete);
        return render(doc,out,{name:`Pure${doc.n}L${doc.T+1}`,mode});
    }
    const {n,T,cut}=prefix(key),doc=JSON.parse(read('join-'+key+'.json')),allowed=[];
    const info=replay(doc,false,(_,id,s,v)=>{
        if(v[0]!=='h') return false;
        assert(!s.absent.length && s.d===cut);
        allowed.push(vec(s.g));return true;
    },observe);
    assert(info.counts.h>0 && !info.counts['?']);
    render(doc,out,{name:`Shape${n}T${T}D${cut}`,allowed,cut,mode});
}
if(require.main===module) {
    const args=process.argv.slice(2),mode=args[0]?.startsWith('--')?args.shift().slice(2):'emit';
    assert(['emit','check','plan'].includes(mode) && args.length);
    for(const k of args) generate(k,mode);
}
module.exports={render};
