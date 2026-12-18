// Offline separation for the two-end proof. The result must be checked independently.
const fs=require('node:fs');
const path=require('node:path');
const assert=require('node:assert/strict');
const {optimize,loadHighs,residual}=require('./condition.js');
const [n,L,maxDepth=14,maxLP=10,cap=20000]=process.argv.slice(2).map(Number);
const M=n-1, file=path.join(__dirname,`tree-${n}-${L}.json`);
const table=fs.readFileSync(path.join(__dirname,'dual.cert'),'utf8').trim().split(/\s+/).map(Number);
if(n===30) table.splice(0,2+29*14);
assert.equal(table.shift(),n);
const K=table.shift(),Q=Array.from({length:n},()=>Array(n).fill(0));
const byPrice=[];
for(let i=0;i<M;++i) for(let j=i+1;j<=M;++j) byPrice.push(Q[i][j]=table.shift());
byPrice.sort((a,b)=>b-a);
const budget=K*L-byPrice.reduce((s,x,i)=>s+(i+1)*x,0);
assert(budget>=0);
const pen=Q.map(row=>row.map(c=>{
    const f=new Int32Array(L+1);
    for(let i=0;i+1<byPrice.length;++i) if(byPrice[i]>byPrice[i+1]) {
        for(let d=1;d<=L;++d) f[d]+=(byPrice[i]-byPrice[i+1])*
           (c>=byPrice[i]?Math.max(0,d-i-2):Math.max(0,i+1-d));
    }
    return f;
}));
const plan={n,L,rows:[]};
const recipes=[];
const gap=Array(n).fill(0),x=Array(n).fill(0);
const used=new Uint8Array(L+1),F=new Int32Array(500);
function interval(i,j) {
    const t=x[j]-x[i];
    if(t<=0 || used[t]) return budget+1;
    used[t]=1;
    return pen[i][j][t];
}
function fill(t,r,freeCount) {
    const a=(t+1)>>1,b=M-(t>>1);
    freeCount=Math.max(freeCount,b-a);
    x[M]=L;
    let cost=0;
    used.fill(0);
    for(let j=0;j<t;++j) {
        if(j&1) {const i=M-1-(j>>1);gap[i]=r[j];x[i]=x[i+1]-r[j];}
        else {const i=j>>1; gap[i]=r[j]; x[i+1]=x[i]+r[j];}
    }
    if(x[b]-x[a]<b-a) return false;
    for(let i=0;i<a;++i) for(let j=i+1;j<=a;++j) cost+=interval(i,j);
    for(let i=b;i<M;++i) for(let j=i+1;j<=M;++j) cost+=interval(i,j);
    if(cost>budget) return false;
    for(let i=0;i<=a;++i) for(let j=b;j<=M;++j) cost+=interval(i,j);
    if(cost>budget) return false;
    let s=0,k=0;
    for(let i=1;i<=L && k<freeCount;++i) if(!used[i]) F[++k]=(s+=i);
    return k===freeCount && F[b-a]<=x[b]-x[a];
}
function compile(t,w) {
    const a=(t+1)>>1,b=M-(t>>1),load=Array(M).fill(0),val=[];
    let h=0;
    for(let i=0;i<M;++i) for(let j=i+1;j<=M;++j) {
        if(j<=a || i>=b || (i<=a && j>=b)) continue;
        const c=w[h++];
        if(!c) continue;
        val.push(c);
        for(let s=i;s<j;++s) load[s]+=c;
    }
    assert.equal(h,w.length);
    val.sort((a,b)=>b-a);
    const v=Math.max(...load.slice(a,b));
    const jumps=[];
    val.push(0);
    for(let i=0;i+1<val.length;++i) if(val[i]!==val[i+1]) jumps.push([i+1,val[i]-val[i+1]]);
    const fixed=[];
    for(let i=0;i<t;++i) fixed.push(v-load[i&1?M-1-(i>>1):i>>1]);
    return {v,fixed,jumps,need:val.length-1};
}
function ok(comp,r) {
    let s=comp.v*L;
    for(let i=0;i<r.length;++i) s-=comp.fixed[i]*r[i];
    for(const [j,c] of comp.jumps) s-=F[j]*c;
    return s>=0;
}
const left=r=>r.filter((_,i)=>!(i&1)),right=r=>r.filter((_,i)=>i&1);
function shape(t) {
    const g=Array.from({length:t},(_,i)=>1<<i);
    // Only the indices are used here.
    return residual(n,left(g),right(g)).edges;
}
function project(t) {
    const a=(t+1)>>1,b=M-(t>>1);
    return recipes.map(({edges,w})=>compile(t,w.filter((_,id)=>{
        const {i,j}=edges[id];
        return j>a && i<b && !(i<=a && j>=b);
    })));
}
async function main() {
    const highs=await loadHighs();
    let group=[[]],done=false;
    const start=Date.now();
    for(let t=1;t<=maxDepth;++t) {
        const a=(t+1)>>1,b=M-(t>>1);
        const edges=shape(t);
        const projected=edges.map(({i,j})=>Q[i][j]);
        const saved=plan.rows[t]=[],pool=[compile(t,projected),...project(t)];
        let need=Math.max(b-a,...pool.map(x=>x.need));
        let cases=[],children=0;
        const i=t&1?a-1:b;
        for(const parent of group) {
            const r=parent.concat(0);
            for(let s=t===2?r[0]+1:1;s<=L;++s) {
                if(pen[i][i+1][s]>budget) continue;
                r[t-1]=s;
                if(!fill(t,r,need) || !ok(pool[0],r)) continue;
                ++children;
                if(pool.every(c=>ok(c,r))) cases.push(r.slice());
            }
            if(cases.length>cap*5) break;
        }
        let lps=0, feasible=0;
        for(let i=0;i<maxLP && t>=6 && cases.length;++i) {
            const r=cases[(i*257+Math.floor(cases.length*.47))%cases.length];
            const o=optimize(highs,n,left(r),right(r));
            ++lps;
            if(o.value<=L+1e-6) ++feasible;
            const w=o.w.map(x=>Math.max(0,Math.round(x*1000000)));
            const row=compile(t,w);
            if(!fill(t,r,row.need)||!ok(row,r)||feasible<=2) {
                saved.push(w); pool.push(row);need=Math.max(need,row.need);
                recipes.push({edges,w});
                cases=cases.filter(g=>fill(t,g,need)&&ok(row,g));
            }
            if(feasible>=3) break;
        }
        console.log(t,'prior',group.length,'basic',children,'LPs',lps,'rows',saved.length,
            'live',cases.length,'ex',cases.length?cases[0].join('-'):'-', 'sec',((Date.now()-start)*.001).toFixed(2));
        if(children>cap*5 || cases.length>cap) break;
        if(!cases.length) {done=true;break;}
        group=cases;
        if(group.length<=8) console.log(group.map(x=>x.join('-')).join(' '));
    }
    fs.writeFileSync(path.join(__dirname,`pool-${n}-${L}.json`),JSON.stringify(plan)+'\n');
    if(done) fs.writeFileSync(file,JSON.stringify(plan)+'\n');
    else console.log('not proved');
}
main().catch(e=>{console.error(e);process.exitCode=1;});
