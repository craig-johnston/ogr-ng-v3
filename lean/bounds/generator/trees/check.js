// Solver-free replay. Derive every branch from the invariant, never
// from a generator-provided list of feasible sources or LP statuses.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const os=require('node:os');
const path=require('node:path');

os.setPriority(os.constants.priority.PRIORITY_LOW);
const read=s=>fs.readFileSync(path.resolve(__dirname,s),'ascii');
const valid=(a,b=100000000)=>Number.isSafeInteger(a) && a>=0 && a<=b;
function state(g,d,absent) {
    const occupied=new Map(),pairs=[],spans=[];
    let duplicate;
    for(const e of absent) {assert(e>0 && e<d && !occupied.has(e));occupied.set(e,null);}
    for(let i=0;i<g.length;++i) {
        let length=0;
        spans.push([]);
        for(let j=i+1;j<=g.length;++j) {
            length+=g[j-1] || NaN;
            const id=pairs.length;
            pairs.push([i,j]);spans[i][j]=length;
            if(!length) continue;
            if(occupied.has(length)) duplicate=[occupied.get(length),id];
            occupied.set(length,id);
        }
    }
    for(let k=1;k<d;++k) assert(occupied.has(k),'missing branch information');
    return {g,d,absent,occupied,pairs,spans,duplicate};
}
// Independently bill each weight layer. A fixed column can be either
// over- or under-covered. A nonfixed column needs nonnegative slack.
function dual(s,w,T,base=false) {
    assert.equal(w.length,s.pairs.length);
    const load=s.g.map(()=>0n),list=[];
    for(let k=0;k<w.length;++k) {
        const [i,j]=s.pairs[k];
        assert(valid(w[k]));
        if(!w[k] || s.spans[i][j]) continue;
        list.push(w[k]);
        for(let t=i;t<j;++t) load[t]+=BigInt(w[k]);
    }
    const seen=s.occupied,threshold=[0n];
    for(let j=1;threshold.length<=list.length;++j)
        if(!seen.has(j)) threshold.push(threshold.at(-1)+BigInt(j));
    let lhs=0n,M=1n;
    list.sort((a,b)=>a-b);
    for(let k=0;k<list.length;++k) {
        const jump=list[k]-(k?list[k-1]:0);
        if(jump) lhs+=BigInt(jump)*threshold[list.length-k];
    }
    for(let i=0;i<s.g.length;++i) if(!s.g[i] && load[i]>M) M=load[i];
    for(let i=0;i<s.g.length;++i) lhs+=(M-load[i])*BigInt(s.g[i] || s.d);
    if(!base) assert(lhs>M*BigInt(T),'dual does not reach target');
    return {M,lhs};
}
function replay(cert,allowPartial=false,custom=null,observe=null) {
    const {n,T,bank,nodes}=cert;
    assert(valid(n,30) && n>=4 && valid(T,700));
    assert(Array.isArray(nodes) && nodes.length>0 && Array.isArray(bank) && bank.length>0);
    const touched=new Set(),counts={},leaves=new Set();
    let maxDepth=0,omissions=0;
    function visit(id,g,d,absent) {
        assert(valid(id,nodes.length-1) && !touched.has(id),'shared or missing subtree');
        touched.add(id);maxDepth=Math.max(maxDepth,d-1);
        const s=state(g,d,absent),v=nodes[id],tag=v[0],r=v[1];
        assert(Array.isArray(v) && typeof tag==='string' && tag.length===1);
        if(observe) observe(id,s,v);
        counts[tag]=(counts[tag]||0)+1;
        if(s.duplicate) {assert.deepEqual(v,['x']);return;}
        if(tag==='d') {
            assert(v.length===2 && valid(r,bank.length-1));dual(s,bank[r],T);
            leaves.add(r);omissions+=+(absent.length>0);
            return;
        }
        if(tag==='?') {assert(allowPartial && v.length===1,'unproved leaf');return;}
        if(custom && custom(cert,id,s,v,visit)) return;
        assert(v.length===2 && valid(r,nodes.length-1) && r>id);
        if(s.occupied.has(d)) {
            const [i,j]=s.pairs[s.occupied.get(d)];
            assert(tag==='a' && j-i>=2);
            visit(r,g,d+1,absent);
            return;
        }
        assert.equal(tag,'b');
        visit(r,g,d+1,[...absent,d]);
        let child=r;
        for(let k=0;k<n-1;++k) if(!g[k]) {
            if(2*k>n-2 && g.join(',')===g.slice().reverse().join(',')) continue;
            const next=g.slice();
            next[k]=d;
            visit(++child,next,d+1,absent);
        }
    }
    const empty=Array(n-1).fill(0);
    const {M,lhs}=dual(state(empty,1,[]),bank[0],T,true);
    visit(0,empty,1,[]);
    assert.equal(touched.size,nodes.length,'unreachable records');
    return {n,T,base:Number((lhs+M-1n)/M),size:touched.size,counts,
        usedTariffs:leaves.size,maxDepth,omissions,complete:!counts['?'] && !counts.h};
}
if(require.main===module) {
    const args=process.argv.slice(2),partial=args[0]==='--partial';
    if(partial) args.shift();
    assert(args.length);
    for(const name of args) {
        const cert=JSON.parse(read(name)),v=replay(cert,partial);
        console.log(v.complete?'PASS':'PARTIAL ONLY',JSON.stringify(v));
    }
}
module.exports={dual,read,valid,replay,state};
