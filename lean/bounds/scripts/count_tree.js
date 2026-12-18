// Count-only measurement (no Lean export): resume the pure shifted search of signed8/trees/shift.js
// `tree` from the saved 40,000-node tree with a larger node cap and report the counts.
// Gap named: shift.js's CLI writes into signed8/trees; this driver writes only to lean9/count.
// usage: node count_tree.js n:T:cap:depth[:resumeFile]
'use strict';
const fs=require('node:fs'),os=require('node:os'),path=require('node:path');
const S=path.resolve(__dirname,'..','signed8','trees');
const {tree,loadHighs}=require(path.join(S,'shift.js'));
const {read}=require(path.join(S,'check.js'));
(async()=>{
    const h=await loadHighs();
    os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
    for(const arg of process.argv.slice(2)) {
        const [n,T,cap,depth,resume]=arg.split(':');
        const priorFile=resume?path.join(__dirname,'count',resume):null;
        const prior=JSON.parse(priorFile?fs.readFileSync(priorFile):read(`shift-${n}-${T}-40000-45.json`));
        const t0=Date.now();
        const {cert}=tree(h,+n,+T,+cap,+depth,null,prior);
        const open=cert.nodes.filter(v=>v[0]==='?').length;
        const by={};for(const v of cert.nodes) by[v[0]]=(by[v[0]]||0)+1;
        const out=path.join(__dirname,'count',`count-${n}-${T}-${cap}.json`);
        fs.writeFileSync(out,JSON.stringify(cert)+'\n',{flag:'wx'});
        console.log('SUMMARY',JSON.stringify({n:+n,T:+T,cap:+cap,nodes:cert.nodes.length,open,closed:open===0,tags:by,bank:cert.bank.length,seconds:Math.round((Date.now()-t0)/1000)}));
    }
})().catch(e=>{console.error(e);process.exitCode=1;});
