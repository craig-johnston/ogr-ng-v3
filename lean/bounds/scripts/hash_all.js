// Hash manifests: MODULES.<family>.sha256 for every Lean source family in formal/, MODULES.chain.sha256
// for the linear-chain emission in formal_chain/, and MANIFEST.sha256 for scripts, logs and results
// (oleans, the clean30 build tree and the large count/*.json files are listed by size + hash only in
// MANIFEST.big.sha256).  `sha256sum -c` format.
'use strict';
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto');
const sha=f=>crypto.createHash('sha256').update(fs.readFileSync(f)).digest('hex');
const num=s=>s.replace(/(\d+)/g,m=>m.padStart(6,'0'));
const fams=new Map();
for(const f of fs.readdirSync('formal').filter(f=>f.endsWith('.lean'))){
    const fam=f.replace(/(C\d+|[A-Z]?\d*)?\.lean$/,'').replace(/(C|p|Hr)\d+$/,'');
    const key=/^Pure(\d+)L(\d+)C\d+/.test(f)?f.match(/^(Pure\d+L\d+)/)[1]:/^Close/.test(f)?f.match(/^(Close\w+?R\d+)C/)[1]:/^Pilot20J182/.test(f)?'Pilot20J182':/^Tail24T386Row0/.test(f)?'Tail24T386Row0':'other';
    if(!fams.has(key))fams.set(key,[]);fams.get(key).push(f);
}
for(const [k,v] of fams){
    v.sort((a,b)=>num(a)<num(b)?-1:1);
    fs.writeFileSync(`MODULES.${k}.sha256`,v.map(f=>`${sha('formal/'+f)} *formal/${f}`).join('\n')+'\n');
    console.log(k,v.length);
}
const ch=fs.readdirSync('formal_chain').filter(f=>f.endsWith('.lean')).sort((a,b)=>num(a)<num(b)?-1:1);
fs.writeFileSync('MODULES.chain.sha256',ch.map(f=>`${sha('formal_chain/'+f)} *formal_chain/${f}`).join('\n')+'\n');
const walk=(d,acc=[])=>{for(const e of fs.readdirSync(d,{withFileTypes:true})){const p=path.join(d,e.name);if(e.isDirectory())walk(p,acc);else acc.push(p);}return acc;};
const small=[],big=[];
const skip=/^(formal|formal_chain|clean30[\\/]src|MANIFEST|MODULES)/;
for(const dir of ['.']){
    for(const p of walk(dir).map(x=>path.relative('.',x)).sort()){
        if(/\.olean(\.|$)|\.ilean|\.ir(\.|$)/.test(p)||skip.test(p))continue;
        const sz=fs.statSync(p).size;
        (sz>20e6||/^count[\\/]/.test(p)||/^clean30[\\/]logs/.test(p)&&false?big:small).push(`${sha(p)} *${p.split(path.sep).join("/")}`);
    }
}
fs.writeFileSync('MANIFEST.sha256',small.join('\n')+'\n');
fs.writeFileSync('MANIFEST.big.sha256',big.join('\n')+'\n');
console.log('manifest',small.length,'big',big.length);
