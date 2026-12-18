// Translate a shifted tree, or a closed piece of it, to the public
// CertTree datatype. The theorem for an interior node is not a bound.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const os=require('node:os');
const path=require('node:path');
const {read,state,dual}=require('./check.js');

os.setPriority(os.constants.priority.PRIORITY_LOW);
const range=n=>Array.from({length:n},(_,i)=>i);
const list=a=>'['+a.join(',')+']';
function pack(pairs,labels) {
    const runs=[];
    let pos=0;
    for(const r of labels) {
        const [i,j]=pairs[r];
        if(runs.length && runs.at(-1)[0]===i && runs.at(-1)[2]+1===j) ++runs.at(-1)[2];
        else runs.push([i,j,j]);
    }
    assert(runs.length<=64);
    let width=0n,bits=0n;
    for(const [i,l,r] of runs) {
        if(pos===i && l===i+1) {
            bits+=BigInt(2*r+1)<<width;width+=6n;
        } else {
            bits+=BigInt(2*(1+i+32*l+1024*r))<<width;width+=17n;
        }
        pos=i+1;
    }
    return '0x'+bits.toString(16);
}
function leaf(s,c,index) {
    const w=c.bank[index],{M}=dual(s,w,c.T);
    const free=range(w.length).filter(i=>w[i] && !s.spans[s.pairs[i][0]][s.pairs[i][1]]);
    const levels=[...new Set(free.map(i=>w[i]))].sort((a,b)=>a-b);
    const cuts=levels.map((t,j)=>{
        const v=pack(s.pairs,free.filter(i=>w[i]>=t));
        return `(${t-(levels[j-1]||0)},p ${v})`;
    });
    return `(.dual ${M} ${list(cuts)} [])`;
}
function material(c,separate=false) {
    const {n,T,nodes}=c;
    const parts=[];
    function go(id,g,d,ex) {
        const s=state(g,d,ex),[tag,r]=nodes[id];
        const children=[];
        let size=1;
        function add(i,u,h) {
            const child=go(i,u,d+1,h);
            children.push(child);size+=child.size;
            return child.expr;
        }
        let expr;
        if(tag==='d') expr=leaf(s,c,r);
        else if(tag==='x') {
            const [u,v]=s.duplicate,p=s.pairs[v].join(' ');
            expr=u===null?`(.conflictEx ${p})`:`(.conflictDup ${s.pairs[u].join(' ')} ${p})`;
        } else if(tag==='a') {
            expr=`(.advance ${s.pairs[s.occupied.get(d)].join(' ')} ${add(r,g,ex)})`;
        } else if(tag==='b') {
            const sym=g.every((v,i)=>v===g.at(-1-i)),miss=add(r,g,[d,...ex]);
            const choices=[];
            for(const i of range(n-1)) if(!g[i] && (!sym || i*2<=n-2)) {
                const G=g.slice();G[i]=d;
                choices.push(`(${i},${add(r+1+choices.length,G,ex)})`);
            }
            expr=`(.branch ${sym} ${miss} ${list(choices)})`;
        } else {assert.equal(tag,'?');expr='UNPROVEN';}
        const deps=children.flatMap(v=>v.deps);
        if(!separate && tag!=='b' && id) return {expr,size,deps};
        const name=`t${id}`;
        parts.push({id,code:expr,size,deps,g,d,ex,name});
        return {expr:name,size,deps:[id]};
    }
    const root=go(0,Array(n-1).fill(0),1,[]);
    assert.equal(root.size,nodes.length);
    return parts;
}
const upstream='LeapsInBounds.Proofs.GolombShiftedPolymatroid';
function piece(c,parts,family,full,imports=[],reusable=false,kernel=false) {
    const {n,T}=c,b=T+1;
    const output=[`import ${upstream}.Bridge`,...imports.map(x=>'import '+x),
        '','set_option maxRecDepth 120000','set_option maxHeartbeats 16000000','',
        `namespace LeapsInBounds.Proofs.${family}`,`open ${upstream}.Core`,`open ${upstream}.Bridge`,
        'open LeapsInBounds.Golomb','','private abbrev p := decPacked 64 0',''];
    const modifier=reusable?'':'private ';
    for(const {code,size,deps,g,d,ex,name} of parts) {
        assert(!code.includes('UNPROVEN'));
        output.push(`-- ${size} nodes in this subtree.`,`${modifier}def ${name} : CertTree := ${code}`,
            `${modifier}theorem ${name}_ok : checkTreeNode ${n} ${b} ${d} ${list(g)} ${list(ex)} [] ${name} = true := by`);
        if(deps.length) {
            output.push(`  dsimp only [${name}, checkTreeNode, checkTreeNode.checkGapChildren, fgSet]`,
                `  rw ${list(deps.map(t=>`t${t}_ok`))}`);
        }
        output.push(kernel?'  decide +kernel':'  decide','');
    }
    if(full) {
        assert(parts.at(-1).id===0);
        output.push(`theorem lower_${n} : LowerBound ${n} ${b} := by`,
            `  refine lowerBound_of_checkTree (root := t0) (subLbs := []) (by decide) ?_ ?_`,
            '  · intro _ _ _ _; exact Nat.zero_le _',
            '  · unfold checkTree; simpa [fgInit] using t0_ok','',`#print axioms lower_${n}`);
    } else output.push(`#print axioms ${parts.at(-1).name}_ok`);
    output.push(`end LeapsInBounds.Proofs.${family}`,'');
    return output.join('\n');
}
// Keep each large dual in its own kernel check. Importing a child
// requires its exact state, not merely the same numeric span.
function slice(c,id) {
    const all=material(c,true),want=new Set([id]);
    for(let i=all.length-1;i>=0;--i)
        if(want.has(all[i].id)) for(const j of all[i].deps) want.add(j);
    const parts=all.filter(p=>want.has(p.id));
    assert(parts.at(-1).id===id && parts.at(-1).size===parts.length);
    return parts;
}
if(require.main===module) {
    for(const opt of process.argv.slice(2)) {
        const [name,pilot]=opt.split(':'),c=JSON.parse(read(name));
        if(pilot && /^node\d+$/.test(pilot)) {
            const id=Number(pilot.slice(4)),parts=slice(c,id);
            const family=`Signed${c.n}L${c.T+1}N${id}`;
            const text=piece(c,parts,family,!id,[],false,true);
            fs.writeFileSync(path.join(__dirname,'formal',family+'.lean'),text,{flag:'wx'});
            console.log(family,'node',id,'nodes',parts.length,'bytes',Buffer.byteLength(text));
            continue;
        }
        const all=material(c),family=`Signed${c.n}L${c.T+1}`;
        const parts=pilot?all.filter(t=>!t.deps.length&&!t.code.includes('UNPROVEN')).slice(0,+pilot):all;
        const s=piece(c,parts,family,!pilot);
        const f=family+(pilot?`Part${pilot}`:'')+'.lean';
        fs.writeFileSync(path.join(__dirname,'formal',f),s,{flag:'wx'});
        console.log(f,'branches',parts.length,'nodes',pilot?parts.reduce((z,p)=>z+p.size,0):c.nodes.length,
            'bytes',Buffer.byteLength(s));
    }
}
module.exports={material,piece,pack,slice,leaf};
