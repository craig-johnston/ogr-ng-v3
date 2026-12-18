// Merge logs/<module>.cost into logs/<Family>.parallel.costs.csv and print totals.
// usage: node summarize.js Pure30L631 [...]
'use strict';
const fs=require('node:fs'),path=require('node:path');
const logs=path.join(__dirname,'logs');
for(const fam of process.argv.slice(2)) {
    const rows=fs.readdirSync(logs).filter(f=>f.startsWith(fam+'C')&&f.endsWith('.cost'))
        .map(f=>fs.readFileSync(path.join(logs,f),'utf8').trim().split(',')).sort((a,b)=>+a[0].match(/C(\d+)$/)[1]-+b[0].match(/C(\d+)$/)[1]);
    fs.writeFileSync(path.join(logs,fam+'.parallel.costs.csv'),'module,src_bytes,exit,wall_s,cpu_s,peak_ws_mb,priority,mask\n'+rows.map(r=>r.join(',')).join('\n')+'\n');
    const s=i=>rows.reduce((t,r)=>t+ +r[i],0),mx=i=>Math.max(...rows.map(r=>+r[i]));
    console.log(fam,'modules',rows.length,'failed',rows.filter(r=>r[2]!=='0').length,'bytes',s(1),'cpu_s',s(4).toFixed(0),'(h '+(s(4)/3600).toFixed(2)+')',
        'wall_sum_s',s(3).toFixed(0),'max_wall',mx(3),'max_cpu',mx(4),'max_peak_MB',mx(5),'mean_peak_MB',(s(5)/rows.length).toFixed(0));
}
