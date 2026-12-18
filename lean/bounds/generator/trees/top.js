// Separate the verified floor from the exact-span obligation. The
// latter is a hypothesis, never discharged by an external search log.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const {read,state,dual,replay}=require('./check.js');
const {leaf}=require('./emit.js');
const {decode}=require('./verify.js');

function* cases() {
    for(const [n,T,first,last=first,cut,chunks] of [
        [20,258,78,80,7,6],[21,288,71],[22,319,81],[24,386,109,111,8,8],
        [28,542,136],[29,585,158,163,11,12],[30,630,173,177,11,10]
    ]) {
        const states=[],shape=cut?`Shape${n}T${T}D${cut}`:null;
        if(shape) {
            const doc=JSON.parse(read(`join-${n}-${T}-${cut}.json`));
            assert(doc.n===n && doc.T===T);
            replay(doc,false,(_,id,s,v)=>{
                if(v[0]!=='h') return false;
                assert(!s.absent.length && s.d===cut);
                states.push(s);
                return true;
            });
            assert(states.length>0);
        }
        yield {n,T,first,last,shape,states,module:shape && `${shape}C${chunks-1}`};
    }
}

function price(s,n,T,w,lo,hi) {
    for(const d of s.occupied.keys()) assert(d<lo);
    const omit=h=>({...s,occupied:new Map(s.occupied).set(h,null)});
    for(let h=lo;h<=hi;++h) dual(omit(h),w,T);
    const raw=leaf(omit(hi),{n,T,bank:[w]},0);
    const [,args]=raw.match(/^\(\.dual (.*) \[\]\)$/);
    return `  refine pricedRange (lo := ${lo}) (hi := ${hi}) ${args} (by decide) ?_ ?_\n  all_goals decide +kernel`;
}

function render({n,T,first,last,shape,states,module},prices) {
    const k=n-1,L=T+1,root=state(Array(k).fill(0),1,[]);
    assert(prices.length===states.length+1);
    const {doc}=decode(`${n}-${T}`);
    const name=`Exact${n}T${T}`,imports=['SignedOmission'];
    if(module) imports.push(module);
    if(n===21) imports.push('Pure21L288C1');
    const text=[...imports.map(m=>`import ${m}`),'',
        'set_option maxRecDepth 120000','set_option maxHeartbeats 16000000',
        `namespace ${name}`,'open SignedFrontier SignedOmission',
        'open LeapsInBounds.Proofs.GolombShiftedPolymatroid.Core',
        'open LeapsInBounds.Golomb LeapsInBounds.Proofs.GolombShiftedPolymatroid.Bridge','',
        'private abbrev p := decPacked 64 0','',
        `theorem floorGaps : GolombGapLowerBound ${n} ${T} := by`];
    if(n===21) text.push('  intro g hg','  by_contra h',
        '  exact (Pure21L288.force g hg (Nat.lt_of_not_le h)).elim (fun a => a) (fun a => a)');
    else text.push(`  refine golombGapLowerBound_of_checkTree (root := ${leaf(root,{...doc,T:T-1},0)})`,
        '    (subLbs := []) (fun _ _ _ _ => Nat.zero_le _) ?_','  decide +kernel');
    text.push('',`theorem floor_checked : LowerBound ${n} ${T} :=`,
        '  lowerBound_of_golombGapLowerBound (by decide) floorGaps','',
        `private theorem start : Forces ${n} ${L} 1 (fgInit ${k}) [] (Need ${n} 1 ${first}) := by`,
        price(root,n,T,prices[0],1,first),'');
    for(const [i,s] of states.entries())
        text.push(`private theorem row${i} : Forces ${n} ${L} ${s.d} [${s.g}] [] (Need ${n} ${first+1} ${last}) := by`,
            price(s,n,T,prices[i+1],first+1,last),'');
    const args=`{g : Nat -> Nat} (hg : IsGolombGaps ${n} g) (short : gapSum g 0 ${k} < ${L})`;
    if(shape) {
        text.push(`private theorem extra ${args}`,`    (hs : ${shape}.Required g) : Need ${n} ${first+1} ${last} g := by`);
        if(states.length===1) text.push('  exact row0 g hg hs short');
        else text.push('  obtain ⟨f, hf, hs⟩ := hs',
            `  simp only [${shape}.shapes, List.mem_cons, List.not_mem_nil, or_false] at hf`,
            '  rcases hf with '+states.map(()=>'rfl').join(' | '),
            ...states.map((_,i)=>`  · exact row${i} g hg hs short`));
        text.push('');
    }
    text.push(`theorem required ${args} : Need ${n} 1 ${last} g := by`);
    if(shape) text.push('  refine through hg short start ?_',`  rcases ${shape}.force g hg short with a | a`,
        '  · exact Or.inl (extra hg short a)','  · refine Or.inr (extra (isGolombGaps_revG hg) ?_ a)',
        `    rw [gapSum_revG g 0 ${k} (by decide)]`,'    exact short');
    else text.push('  refine start g hg ?_ short',
        '  refine ⟨by decide, fgInit_length _, fun i hi => Or.inl ⟨fgGet_fgInit _ _, hg.1 i hi⟩, ?_⟩',
        '  intro x h; simp [memNat] at h');
    text.push('','-- The exact-span exclusion is still an input to this implication.',
        `def Pending : Prop := forall g, IsGolombGaps ${n} g -> gapSum g 0 ${k} = ${T} ->`,
        `  ${shape?shape+'.Required g -> ':''}Need ${n} 1 ${last} g -> False`,'',
        `theorem lower_if (close : Pending) : LowerBound ${n} ${L} := by`,
        shape?`  apply ${shape}.lower_if`:'  apply lowerBound_of_golombGapLowerBound (by decide)',
        `  intro g hg${shape?' hs':''}`,'  by_contra h',
        `  have lo : ${T} ≤ gapSum g 0 ${k} := floorGaps g hg`,
        `  have hi : gapSum g 0 ${k} < ${L} := Nat.lt_of_not_le h`,
        `  exact close g hg (Nat.le_antisymm (Nat.le_of_lt_succ hi) lo) ${shape?'hs ':''}(required hg hi)`,'',
        '#print axioms floor_checked','#print axioms required','#print axioms lower_if',`end ${name}`,'');
    return {name,source:text.join('\n')};
}

if(require.main===module) {
    const bank=JSON.parse(read('top.json'));
    for(const row of cases()) {
        const {name,source}=render(row,bank[row.n]),f=path.join(__dirname,'formal',name+'.lean');
        if(process.argv[2]==='--emit') fs.writeFileSync(f,source,{flag:'wx'});
        else assert.equal(fs.readFileSync(f,'utf8'),source,name);
        console.log('PASS price inputs only',name,'first',row.first,'shapes',row.states.length,'through',row.last);
    }
}
module.exports={cases};
