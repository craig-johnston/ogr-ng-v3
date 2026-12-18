// Four-component deterministic mixture: bootstrap the walk IDs within each tilt,
// retaining the baseline and all alternative subtree sizes as a single observation.
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const assert = require('node:assert/strict');
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const read=f=>fs.readFileSync(path.join(__dirname,f),'utf8').trim().split(/\r?\n/);
const sum=(a,fn)=>a.reduce((s,x,i)=>s+fn(x,i),0);
const quantile=(a,q)=>a.slice().sort((x,y)=>x-y)[Math.floor((a.length-1)*q)];
const median=a=>quantile(a,.5);
const f=x=>x.toFixed(4);
const fmt=x=>x.toPrecision(6);
const ess=a=>sum(a,x=>x)**2/sum(a,x=>x*x);
const output=['sample,arm,walks,ESS,raw_nodes,est_nodes,fraction,q025,q975,panel_walks,panel_nodes,median_ms,ns_node,speed,min,max,active_ESS,weighted_speed,weighted_ns_node'];
function analyze(tag) {
    const lines=read(tag+'.txt'),modes=lines.shift().split(' ').slice(5);
    const a=[],times=Object.fromEntries(modes.map(x=>[x,[]]));
    for(const line of lines) {
        const row=line.split(' ');
        if(row[0]==='time') {
            times[row[2]].push({nodes:+row[3],ms:+row[4]});
        } else if(row[0]==='median_ns') {
            a[+row[1]].time=row.slice(2).map(Number);
        } else {
            const [id,tilt,q,u,alive,...raw]=row.map(Number);
            assert(id===a.length && tilt===id%4 && q>0 && raw.length===modes.length);
            assert(raw[1]<=raw[0] && (!modes.includes('joint') || raw[3]<=raw[2]));
            if(modes.includes('color')) assert(raw.at(-1)<=raw[0]);
            a.push({q,u,alive,raw,w:raw.map(x=>u+x/q)});
        }
    }
    const N=a.length,exact=N===1;
    assert(exact || N%4===0);
    const total=modes.map((_,i)=>sum(a,r=>r.w[i]));
    const base=a.map(r=>r.w[0]),upper=sum(a,r=>r.u);
    const panel=a.filter(r=>r.time),active=panel.filter(r=>r.raw[0]>0);
    const panelCount=exact?1:Math.ceil((a.findLastIndex(r=>r.time)+1)/4)*4;
    const btimes=times[modes[0]].map(r=>r.ms);
    const wt=modes.map((_,i)=>sum(active,r=>r.time[i]/r.q));
    const effective=ess(base), effPanel=ess(active.map(r=>r.raw[0]/r.q));
    const reps=exact?0:1200,boot=modes.map(()=>[]);
    let z=0x76543210;
    for(let b=0;b<reps;++b) {
        const v=modes.map(()=>0);
        for(let i=0;i<N;++i) {
            z^=z<<13;z^=z>>>17;z^=z<<5;
            const w=a[Math.floor((z>>>0)/4294967296*(N/4))*4+(i&3)].w;
            for(let j=0;j<v.length;++j) v[j]+=w[j];
        }
        for(let j=0;j<v.length;++j) boot[j].push(v[j]/v[0]);
    }
    console.log(tag,'nwalk',N,'ESS',effective.toFixed(1),'upper%',f(upper*100/total[0]),
        'max%',f(Math.max(...base)*100/total[0]),'timed',panelCount,'positive',active.length,'timing ESS',effPanel.toFixed(1));
    if(!exact) {
        const top=a[base.indexOf(Math.max(...base))];
        for(const mode of ['swap','joint']) if(modes.includes(mode)) {
            const j=modes.indexOf(mode);
            const halves=[a.slice(0,N/2),a.slice(N/2)].map(b=>f(sum(b,r=>r.w[j])/sum(b,r=>r.w[0])));
            console.log(' sensitivity',mode,'more_than_base',a.filter(r=>r.raw[j]>r.raw[0]).length,
                'omit_top',f((total[j]-top.w[j])/(total[0]-top.w[0])),'halves',...halves);
        }
    }
    for(let j=0;j<modes.length;++j) {
        const mode=modes[j],t=times[mode],ms=median(t.map(r=>r.ms)),r=total[j]/total[0];
        const lo=exact?r:quantile(boot[j],.025),hi=exact?r:quantile(boot[j],.975);
        const ratios=t.map((p,i)=>btimes[i]/p.ms);
        const nodes=sum(panel,p=>p.raw[j]);
        assert(t.every(p=>p.nodes===nodes));
        const ns=ms*1e6/nodes,eff=wt[0]/wt[j],wns=wt[j]/sum(active,p=>p.raw[j]/p.q);
        const raw=sum(a,p=>p.raw[j]);
        console.log(' ',mode,raw,fmt(total[j]/N),f(r),`[${f(lo)},${f(hi)}]`,ms.toFixed(2),
            ns.toFixed(2),f(median(ratios)),`[${f(Math.min(...ratios))},${f(Math.max(...ratios))}]`,f(eff),wns.toFixed(2));
        output.push([tag,mode,N,f(effective),raw,fmt(total[j]/N),f(r),f(lo),f(hi),panelCount,nodes,
            f(ms),f(ns),f(median(ratios)),f(Math.min(...ratios)),f(Math.max(...ratios)),f(effPanel),f(eff),f(wns)].join(','));
    }
}
const tags=process.argv.slice(2);
for(const tag of tags) analyze(tag);
if(!tags.length) {
    for(const file of fs.readdirSync(__dirname).filter(x=>/^(hold|graph)\d+\.txt$/.test(x)).sort()) analyze(file.slice(0,-4));
    fs.writeFileSync(path.join(__dirname,'results.csv'),output.join('\n')+'\n');
    const refs=read('verify2.txt').filter(x=>x.startsWith('ref ')).map(x=>x.split(' ')).filter(x=>+x[3]);
    for(const n of [25,27,28,29,30,'all']) {
        const b=refs.filter(r=>n==='all'||+r[1]===n);
        console.log('golden',n,b.length,'solutions',sum(b,r=>+r[4]),'v31 plus swap joint color',
            ...[6,7,8,9,10].map(j=>sum(b,r=>+r[j])));
    }
}
