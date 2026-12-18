// LP is only a cut finder. In the engine each inequality is checked in integers.
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const assert = require('node:assert/strict');
const old = process.env.OGR_OLD || '<dnetc-client-base>/ogr';
const highsLoader = require(path.join(old,'novel_poc/n2_bounds/node_modules/highs'));
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const read = p => fs.readFileSync(path.join(__dirname,p),'utf8');
const pivot = process.argv.includes('--pivot');
const train = read(pivot?'pivot.txt':process.argv.includes('--explore')?'train.txt':'train20.txt')
    .trim().split(/\r?\n/).map(l=>l.split(' ').map(Number));
const sum = (a,f) => a.reduce((s,x)=>s+f(x),0);
const mean = a => {
    const w = sum(a,r=>r[2]);
    return a[0].map((_,i)=>sum(a,r=>r[2]*r[i])/w);
};
let highs;
const W0 = [17,33,49,65,81,97,113,129,145,161,177,193];
function plane(k,r,fb,history,windows=W0,rho=0) {
    const e=[];
    for(let j=1;j<=k;j++) for(let i=-history;i<j;i++) e.push([i,j]);
    const lb = Array(k).fill(1);
    lb[0]=Math.max(fb,1);
    const costs=lb.map((_,i)=>1+rho*((i<r[22]?1:0)+(i<r[23]?1:0)));
    const model=highs.createModel({
        numCols:k,numRows:0,sense:highs.constants.objectiveSense.minimize,
        colCost:costs,colLower:lb,colUpper:Array(k).fill(highs.infinity),
        rowLower:[],rowUpper:[],matrix:{format:'csr',numCols:k,numRows:0,starts:[0],indices:[],values:[]}
    });
    const rows=[];
    model.options.set({output_flag:false,presolve:'off'});
    for(let it=0;it<100;++it) {
        const res=model.run();
        assert.equal(res.modelStatus,highs.constants.modelStatus.optimal);
        const sol=model.getSolution(), pos=[0];
        for(const g of sol.colValue) pos.push(pos.at(-1)+g);
        const cols=[], values=[], lower=[],starts=[0];
        for(const w of windows) {
            const d=e.map(([i,j])=>pos[j]-(i<0?-r[6-i]:pos[i]));
            const cap=r[9+((w-1)>>4)];
            if(sum(d,v=>Math.max(0,w-v))<=cap+1e-6) continue;
            const ids=d.flatMap((v,i)=>v<w-1e-8?[i]:[]);
            const v=Array(k).fill(0);
            let rhs=ids.length*w-cap;
            for(const id of ids) {
                const [i,j]=e[id];
                if(i<0) rhs-=r[6-i];
                for(let b=Math.max(i,0);b<j;b++) ++v[b];
            }
            v.forEach((a,i)=>{if(a){cols.push(i);values.push(a);}});
            starts.push(cols.length);
            lower.push(rhs);
            rows.push({w,ids});
        }
        if(!lower.length) {
            const cert=rows.map((x,i)=>({...x,v:sol.rowDual[i]})).filter(x=>x.v>1e-8);
            model.dispose();
            return {k,history,cert,rho};
        }
        model.addRows({lower,upper:Array(lower.length).fill(highs.infinity),
            matrix:{format:'csr',numRows:lower.length,numCols:k,starts,indices:cols,values}});
    }
    throw Error('iteration limit');
}
function integer({k,history,cert,rho},left=0,right=0) {
    const e=[];
    for(let j=1;j<=k;j++) for(let i=-history;i<j;i++) e.push([i,j]);
    let scale=1;
    while(scale<10000 && !cert.every(x=>Math.abs(scale*x.v-Math.round(scale*x.v))<1e-6)) scale++;
    const rows=cert.map(({w,ids,v})=>({w,ids,m:Math.round(v*scale)})).filter(x=>x.m);
    const g=Array(k).fill(0), a=Array(3).fill(0), c=Array(12).fill(0);
    let p=0;
    for(const {w,ids,m} of rows) {
        c[(w-17)>>4]+=m;
        p+=m*w*ids.length;
        for(const id of ids) {
            const [i,j]=e[id];
            if(i<0) a[-1-i]+=m;
            for(let b=Math.max(i,0);b<j;b++) g[b]+=m;
        }
    }
    const u=Math.round(rho*scale);
    for(let i=0;i<right;++i) g[i]-=u*(1+(i<left));
    const v=Math.max(...g), b=v-g[0];
    for(let i=1;i<k;i++) p+=v-g[i];
    return {k,v,b,p,a,c,history,rows,u,left,right};
}
function bound({v,b,p,a,c,u},r) {
    let rhs=v*r[4]-p+(u?u*r[24]:0);
    for(let i=0;i<3;i++) rhs+=a[i]*r[i+7];
    for(let i=0;i<12;i++) rhs+=c[i]*r[i+10];
    return b ? Math.floor(rhs/b) : rhs<0 ? -1 : 1000;
}
function quality(planes,rows) {
    const cut=r=>Math.min(...planes.map(p=>bound(p,r)));
    const total=sum(rows,r=>r[2]);
    return [100*sum(rows,r=>r[2]*(cut(r)<r[5]))/total,100*sum(rows,r=>r[2]*(cut(r)<r[6]))/total,
            sum(rows,r=>r[2]*Math.max(0,r[6]-Math.max(r[5]-1,cut(r))))/total].map(x=>x.toFixed(2)).join('/');
}
function explore(){
    const certs=[];
    for(let k=10;k<=18;++k) {
        const all=train.filter(r=>r[3]===k);
        const avg=mean(all);
        const cuts=[];
        for(const history of [0,1,3]) {
            for(const fb of [avg[5],avg[6]]) {
                const p=integer(plane(k,avg,fb,history));
                cuts.push(p);
                console.log(k,history,Math.round(fb),p.v,p.b,p.p,p.a.join(','),p.c.map((x,i)=>x?`${W0[i]}:${x}`:'').filter(Boolean).join(','),quality([p],all));
            }
        }
        console.log('all',k,quality(cuts,all));
        certs.push(cuts);
    }
    fs.writeFileSync(path.join(__dirname,'planes.json'),JSON.stringify(certs));
}
function compile(k) {
    const rows=train.filter(r=>r[3]===k && (k>=10?r[0]>=29:r[0]===20));
    // Give each order equal total weight. Shrink importance weights for the fitting stage only.
    for(const n of [20,29,30]) {
        const a=rows.filter(r=>r[0]===n), total=sum(a,r=>Math.sqrt(r[2]));
        for(const r of a) r[2]=Math.sqrt(r[2])/total;
    }
    const avg=mean(rows), pool=new Map();
    for(const f of [.65,.8,1,1.2,1.4]) for(const gap of [0,8,25,50]) {
        const r=avg.map((x,i)=>i>=10?x*f:x);
        r[7]=gap;
        for(const fb of [1,avg[5],avg[6],avg[6]*1.4]) {
            const c=integer(plane(k,r,fb,gap?1:0,W0.slice(0,8)));
            if(c.v>3000 || sum(c.c,x=>x)>270) continue;
            pool.set([c.v,c.b,c.p,...c.a,...c.c].join(','),c);
        }
    }
    // Greedily minimise an estimate of remaining children. A first slot is guaranteed at fb.
    const current=rows.map(r=>Math.min(r[4],r[6]+20));
    const evaluate=(z,r)=>z<r[5]?0:1+(z-r[5])*.05;
    const out=[];
    for(let lane=0;lane<8;lane++) {
        let best=null, bestCost=Infinity;
        for(const c of pool.values()) {
            if(out.includes(c)) continue;
            if(lane===0 && c.history) continue;
            let cost=0;
            for(let i=0;i<rows.length;++i) {
                const r=rows[i];
                cost+=r[2]*evaluate(Math.min(current[i],bound(c,r)),r);
            }
            if(cost<bestCost) {bestCost=cost; best=c;}
        }
        assert(best);
        out.push(best);
        rows.forEach((r,i)=>{current[i]=Math.min(current[i],bound(best,r));});
    }
    console.log('rank',k,'training rows',rows.length,'pool',pool.size,'kill%/lower%/trim (1,4,8 planes)',
        ...[1,4,8].map(l=>quality(out.slice(0,l),rows)));
    return out;
}
function extra() {
    const groups=new Map();
    for(const r of train) {
        if(r[23]===0 && r[3]>=7) continue;
        const id=[r[3],r[22],r[23]].join(',');
        if(!groups.has(id)) groups.set(id,[]);
        groups.get(id).push(r);
    }
    const certs=[];
    console.log('k,p-d,q-d rows pool weighted kill/lower/trim over WT, using 8 cuts');
    for(const [id,rows] of groups) {
        const [k,left,right]=id.split(',').map(Number);
        for(const r of rows) r[2]=Math.sqrt(r[2]);
        const avg=mean(rows), pool=new Map();
        avg[22]=left; avg[23]=right;
        for(const f of [.83,1,1.15]) for(const a of [0,1,2]) {
            const r=avg.map((x,i)=>i>=10&&i<22?x*f:x);
            r[7]=a===2?Math.min(avg[7],10):avg[7];
            r[8]=a===2?Math.min(avg[8],30):avg[8];
            for(const fb of [avg[5],avg[6]]) for(const rho of (right<2?[0]:[0,.25,1,3])) {
                const c=integer(plane(k,r,fb,a,W0.slice(0,k<7?4:8),rho),left,right);
                if(c.v>3000 || c.u>3000 || c.v<=0 || sum(c.c,x=>x)>270 || Math.max(...c.a)>3000) continue;
                pool.set([c.v,c.u,c.b,c.p,...c.a,...c.c].join(','),c);
            }
        }
        const current=rows.map(r=>r[6]), list=[];
        for(let lane=0;lane<8;++lane) {
            let best=null, gain=-1;
            for(const c of pool.values()) {
                if(list.includes(c)) continue;
                let value=0;
                for(let j=0;j<rows.length;++j) {
                    const r=rows[j],lim=current[j];
                    if(lim<r[5]) continue;
                    const z=bound(c,r);
                    if(z<lim) value+=r[2]*((z<r[5]?1:0)+.04*(lim-Math.max(z,r[5])));
                }
                if(value>gain) {gain=value; best=c;}
            }
            if(!best) best=list[0];
            assert(best);
            list.push(best);
            rows.forEach((r,i)=>{current[i]=Math.min(current[i],bound(best,r));});
        }
        console.log(id,rows.length,pool.size,quality(list,rows));
        certs.push(...list);
    }
    const txt=certs.map(c=>[c.k,c.left,c.right,c.u,c.history,c.rows.length,
        ...c.rows.flatMap(t=>[t.m,t.w,t.ids.length,...t.ids])].join(' ')).join('\n')+'\n';
    fs.writeFileSync(path.join(__dirname,'pivot.cert'),txt);
}
async function main(){
    highs=await highsLoader();
    if(pivot) return extra();
    if (process.argv.includes('--explore')) return explore();
    const list=[];
    for(let k=7;k<=14;++k) list.push(...compile(k));
    const txt=list.map(c=>[c.k,c.history,c.rows.length,
        ...c.rows.flatMap(t=>[t.m,t.w,t.ids.length,...t.ids])].join(' ')).join('\n')+'\n';
    fs.writeFileSync(path.join(__dirname,'cuts.cert'),txt);
}
main().catch(e=>{console.error(e);process.exitCode=1;});
