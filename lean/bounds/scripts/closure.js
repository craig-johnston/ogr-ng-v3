// Import closure of a module over the local source roots (lean9/formal, signed8/trees/formal);
// modules not found locally are reported as external (Mathlib / Lean core). Prints sha256 + git
// blob id of every local file and greps for forbidden constructs.
// usage: node closure.js Pure30L631C236 > closure-30.txt
'use strict';
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto'),cp=require('node:child_process');
const roots=[path.join(__dirname,'formal'),path.resolve(__dirname,'..','signed8','trees','formal')];
const find=m=>{for(const r of roots){const f=path.join(r,...m.split('.'))+'.lean';if(fs.existsSync(f))return f;}return null;};
const seen=new Map(),ext=new Set();
(function go(m){
    if(seen.has(m)||ext.has(m))return;
    const f=find(m);
    if(!f){ext.add(m);return;}
    seen.set(m,f);
    for(const l of fs.readFileSync(f,'utf8').split(/\r?\n/)){const x=l.match(/^import\s+(\S+)/);if(x)go(x[1]);}
})(process.argv[2]);
const bad=/\b(sorry|native_decide|axiom|partial|unsafe|implemented_by|extern|opaque|@\[csimp\]|ofReduceBool|trustCompiler)\b/;
let hits=0;
const rows=[];
for(const [m,f] of [...seen].sort()){
    const buf=fs.readFileSync(f),t=buf.toString('utf8');
    const lines=t.split(/\r?\n/).filter(l=>bad.test(l.replace(/--.*$/,'').replace(/\/-.*?-\//g,'')) && !/^\s*(\/-|--)/.test(l));
    hits+=lines.length;
    const blob=cp.spawnSync('git',['hash-object',f],{encoding:'utf8'}).stdout.trim();
    rows.push(`${crypto.createHash('sha256').update(buf).digest('hex')} ${blob} ${buf.length} ${m} ${path.relative(path.resolve(__dirname,'..'),f)}${lines.length?'  FORBIDDEN: '+lines.slice(0,3).join(' | ').slice(0,150):''}`);
}
console.log('# local modules',seen.size,'external roots',[...new Set([...ext].map(x=>x.split('.')[0]))].join(','),'external modules',ext.size,'forbidden-token lines',hits);
console.log('# sha256 gitblob bytes module path');
console.log(rows.join('\n'));
console.log('# external:',[...ext].sort().join(' '));
