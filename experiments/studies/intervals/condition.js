// A conditional version of the LN bound. Marks are specified by gaps from each end.
const path = require('node:path');
const os = require('node:os');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const old = process.env.OGR_OLD || '<dnetc-client-base>/ogr';
const loadHighs = require(path.join(old,'novel_poc/n2_bounds/node_modules/highs'));
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const sum = a => a.reduce((s,x)=>s+x,0);
const ends = g => {
    const a=[0];
    for (const x of g) a.push(a.at(-1)+x);
    return a;
};
function residual(n,A,B) {
    const x=ends(A), y=ends(B), m=n+1-x.length-y.length;
    const fixed=new Set();
    for (const side of [x,y]) for(let j=1;j<side.length;++j) for(let i=0;i<j;++i) {
        const t=side[j]-side[i];
        if(fixed.has(t)) return null;
        fixed.add(t);
    }
    const edges=[];
    for(let i=0;i<n-1;++i) for(let j=i+1;j<n;++j) {
        const l=Math.max(0,i-A.length),r=Math.min(m,j-A.length);
        if(l>=r || (l===0 && r===m)) continue;
        const extra=(i<A.length?x.at(-1)-x[i]:0)+(n-1-j<B.length?y.at(-1)-y[n-1-j]:0);
        edges.push({l,r,extra,i,j});
    }
    const F=[0];
    for(let t=1;F.length<=edges.length;++t) if(!fixed.has(t)) F.push(t);
    return {n,m,F,edges,known:x.at(-1)+y.at(-1)};
}
function optimize(highs,n,A,B) {
    const data=residual(n,A,B);
    if(!data) return null;
    const {m,F,edges,known}=data;
    const model=highs.createModel({
        numCols:m,numRows:0,sense:highs.constants.objectiveSense.minimize,
        colCost:Array(m).fill(1),colLower:Array(m).fill(0),colUpper:Array(m).fill(highs.infinity),
        rowLower:[],rowUpper:[],matrix:{format:'csr',numCols:m,numRows:0,starts:[0],indices:[],values:[]}
    });
    model.options.set({output_flag:false,presolve:'off'});
    const subsets=[];
    for(let it=0;it<300;++it) {
        const res=model.run();
        assert.equal(res.modelStatus,highs.constants.modelStatus.optimal);
        const sol=model.getSolution(), pos=[0];
        for(const a of sol.colValue) pos.push(pos.at(-1)+a);
        const d=edges.map(({l,r,extra})=>pos[r]-pos[l]+extra);
        const ord=d.map((_,i)=>i).sort((a,b)=>d[a]-d[b]);
        const vio=[0];
        for(let j=1;j<=ord.length;++j) vio.push(vio.at(-1)+F[j]-d[ord[j-1]]);
        const top=vio.map((_,i)=>i).filter(i=>vio[i]>1e-6&&vio[i]>vio[i-1]&&!(vio[i]<vio[i+1]))
            .sort((a,b)=>vio[b]-vio[a]).slice(0,24);
        if(!top.length) {
            const w=Array(edges.length).fill(0);
            subsets.forEach((ids,i)=>{for(const id of ids) w[id]+=sol.rowDual[i];});
            model.dispose();
            return {value:known+pos.at(-1),it,gaps:Array.from(sol.colValue),w,...data};
        }
        const indices=[],values=[],starts=[0],lower=[];
        for (const count of top) {
            const ids=ord.slice(0,count);
            const row=Array(m).fill(0);
            let rhs=sum(F.slice(1,1+count));
            for(const id of ids) {
                const {l,r,extra}=edges[id];
                rhs-=extra;
                for(let j=l;j<r;++j) ++row[j];
            }
            row.forEach((a,i)=>{if(a){indices.push(i);values.push(a);}});
            starts.push(indices.length);lower.push(rhs);subsets.push(ids);
        }
        model.addRows({lower,upper:Array(top.length).fill(highs.infinity),
            matrix:{format:'csr',numRows:top.length,numCols:m,starts,indices,values}});
    }
    throw Error('did not converge');
}
async function main() {
    const highs=await loadHighs();
    for(const n of [29,30]) {
        const A=[1,3,6,14,43,29],B=[2,5,8,21,44,26];
        for(let a=1;a<=5;++a) {
            const s=optimize(highs,n,A.slice(0,a),B.slice(0,a));
            if(s) console.log(n,a,s.it,s.value.toFixed(5),s.gaps.map(x=>+x.toFixed(2)).join(' '));
        }
    }
}
if(require.main===module) main().catch(e=>{console.error(e);process.exitCode=1;});
module.exports={residual,optimize,loadHighs};
