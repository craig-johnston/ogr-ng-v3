// Check a self-contained tree, not the generator's frontier list or totals.
// The reservation trace must agree byte for byte with a fresh integer run.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const {spawnSync}=require('node:child_process');
const {brotliDecompressSync}=require('node:zlib');
const {replay,valid}=require('./check.js');

const targets=['20-258','21-288','22-319','24-386','28-542','29-585','30-630'];
function decode(key) {
    assert(targets.includes(key));
    const bytes=fs.readFileSync(path.join(__dirname,key+'.tree.br'));
    const doc=JSON.parse(brotliDecompressSync(bytes,{maxOutputLength:32000000}));
    assert.equal(doc.n+'-'+doc.T,key);
    return {doc,bytes:bytes.length};
}
function expand(doc) {
    const jobs=[],trace=[],cuts={};
    let suffix=0;
    const info=replay(doc,false,(_,id,s,v)=>{
        if(v[0]!=='h') return false;
        const [,r,word]=v;
        assert(v.length===3 && valid(r,doc.bank.length-1) && typeof word==='string');
        assert(/^[XDULPa-z01]+$/.test(word));
        assert(s.d<=doc.T && s.g.every(g=>valid(g,s.d-1)));
        const w=doc.bank[r];
        assert(w.length===s.pairs.length && w.every(x=>valid(x,1000000)));
        // No column for ex: a label below d is already fixed or forbidden.
        // State reconstruction verified that the union covers all of 1..d-1.
        jobs.push([id,s.d,...s.g,...w].join(' '));
        trace.push(`${id} ${word}`);
        cuts[s.d]=(cuts[s.d]||0)+1;
        suffix+=word.length;
        return true;
    });
    const {n,T,base,size}=info;
    assert(n>=18 && jobs.length>0 && jobs.length===info.counts.h);
    assert(suffix<=350000 && jobs.length<=50000);
    let earlier=0;
    if(base<T) {
        const prior=replay(doc.earlier);
        assert(prior.complete && prior.n===n && prior.T===T-1);
        earlier=prior.size;
    } else assert(doc.earlier===undefined);
    const prefix=size-jobs.length;
    const counts={prefix,jobs:jobs.length,suffix,total:prefix+suffix,earlier,cuts};
    return {counts,trace,input:[`${n} ${T} ${jobs.length}`,...jobs,''].join('\n')};
}
function verify(key,exe) {
    const {doc,bytes}=decode(key),{n,T}=doc;
    const {input,trace,counts}=expand(doc);
    const p=spawnSync(exe,['-','4','12','350000','--trace'],{
        input,cwd:__dirname,encoding:'utf8',maxBuffer:4*1024*1024
    });
    if(p.error) throw p.error;
    assert.equal(p.status,0,p.stderr);
    const rows=p.stdout.trimEnd().split(/\r?\n/);
    const {jobs,suffix}=counts;
    assert.equal(rows.length,jobs+4,'incomplete trace');
    assert.equal(rows.at(-1),`PASS ${n} ${T} mode 4 depth 12 processed ${jobs}/${jobs} open 0 nodes ${suffix} controls 2`);
    for(let i=0;i<jobs;++i) assert.equal(rows[i],trace[i],`wrong reservation trace in job ${i}`);
    console.log('PASS integer',n,'bound',T+1,JSON.stringify({...counts,bytes}));
}
if(require.main===module) {
    const args=process.argv.slice(2),exe=process.env.NET_CHECKER ||
        path.join(__dirname,process.platform==='win32'?'net4.exe':'net4');
    for(const key of args.length?args:targets) verify(key,exe);
}
module.exports={targets,expand,decode};
