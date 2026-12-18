// Timing cross-check, not a new full-tree survey. Probability proportional to
// archived v3.1 subtree work / proposal, after omitting the fitting walk IDs.
const fs=require('node:fs');
const path=require('node:path');
const os=require('node:os');
const assert=require('node:assert/strict');
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const old=process.env.OGR_OLD||'<dnetc-client-base>/ogr';
const archived=fs.readFileSync(path.join(old,'math_poc/survey_fixed_walks_v312.tsv'),'utf8')
    .trim().split(/\r?\n/).slice(1).map(r=>r.split('\t').map(Number));
const sum=(a,f)=>a.reduce((s,x,i)=>s+f(x,i),0);
const f=x=>x.toFixed(4);
for(const n of [29,30]) {
    const offset=n===29?1024:2048, count=n===29?256:512;
    const full=archived.filter(r=>r[0]===n && r[3]>=offset);
    const a=full.filter(r=>r[14]>0),total=sum(a,r=>r[14]/r[10]),upper=sum(full,r=>r[12]);
    const panel=[];
    let z=0xc10c1500+n;
    for(let i=0;i<count;++i) {
        z^=z<<13;z^=z>>>17;z^=z<<5;
        let t=(z>>>0)*total/4294967296;
        const r=a.find(r=>(t-=r[14]/r[10])<0);
        assert(r);
        panel.push(r);
    }
    const ids=panel.map(r=>[r[3],r[8],r[9],r[10],r[14]].join(' ')).join('\n')+'\n';
    const idPath=path.join(__dirname,`panel${n}.ids`);
    console.log('panel',n,'draws',panel.length,'distinct',new Set(panel.map(r=>r[3])).size,'raw',sum(panel,r=>r[14]));
    if(process.argv.includes('--draw')) {fs.writeFileSync(idPath,ids);continue;}
    assert.equal(fs.readFileSync(idPath,'utf8'),ids);
    const txt=fs.readFileSync(path.join(__dirname,`panel${n}.txt`),'utf8').trim().split(/\r?\n/);
    const variants=txt.shift().split(' ').slice(5);
    const obs=txt.splice(0,count).map(row=>row.split(' ').slice(5).map(Number));
    const timings=txt.filter(row=>row.startsWith('median_ns ')).map(row=>row.split(' ').slice(2).map(Number));
    assert.equal(timings.length,count);
    assert(obs.every((v,i)=>v[0]===panel[i][14]));
    const price=j=>sum(timings,(r,i)=>r[j]/obs[i][0])/count;
    for(const [j,label] of variants.entries()) {
        const frac=sum(obs,r=>r[j]/r[0])/count;
        const tm=price(j),ratio=tm/price(0);
        const nodeSE=Math.sqrt(sum(obs,r=>(r[j]/r[0]-frac)**2)/(count*(count-1)));
        const timeSE=Math.sqrt(sum(timings,(r,i)=>((r[j]-ratio*r[0])/obs[i][0])**2)/(count*(count-1)))/price(0);
        console.log(label,'sub_fraction',f(frac),'MCse',f(nodeSE),'with_upper',f((frac*total+upper)/(total+upper)),
            'ns/base',f(tm),'ns/visited',f(tm/frac),'time_fraction',f(ratio),'MCse',f(timeSE),'speed',f(1/ratio));
    }
    const j=variants.indexOf('joint'),s=variants.indexOf('swap');
    const delta=price(j)/price(s);
    const se=Math.sqrt(sum(timings,(r,i)=>((r[j]-delta*r[s])/obs[i][0])**2)/(count*(count-1)))/price(s);
    console.log('joint/swap time ratio',f(delta),'MCse',f(se));
}
