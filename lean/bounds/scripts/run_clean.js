// Independent re-check of a module's whole local import closure from a CLEAN source copy:
//   1. copy only the closure's .lean files into <out>/src (no oleans, no logs from earlier runs)
//   2. compile every module with the pinned toolchain into <out>/src (fresh .olean), DAG-parallel
//   3. replay every freshly built olean with leanchecker (kernel replay of its declarations,
//      independent of the elaborator) -- one leanchecker run per module
// Mathlib/Lean core come from the pinned project's existing build (not rebuilt here).
// usage: node run_clean.js <EntryModule> <outDir> [--workers N] [--skip-check]
'use strict';
const fs=require('node:fs'),os=require('node:os'),path=require('node:path'),cp=require('node:child_process'),crypto=require('node:crypto');
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const args=process.argv.slice(2);
const entry=args[0],out=path.resolve(args[1]);
let workers=8;const skipCheck=args.includes('--skip-check');
if(args.includes('--workers'))workers=+args[args.indexOf('--workers')+1];
const roots=[path.join(__dirname,'formal'),path.resolve(__dirname,'..','signed8','trees','formal')];
const find=m=>{for(const r of roots){const f=path.join(r,...m.split('.'))+'.lean';if(fs.existsSync(f))return f;}return null;};
const mods=new Map();
(function go(m){
    if(mods.has(m))return;const f=find(m);if(!f)return;
    const deps=[...fs.readFileSync(f,'utf8').matchAll(/^import\s+(\S+)/gm)].map(x=>x[1]);
    mods.set(m,{f,deps:deps.filter(d=>find(d)),state:'wait',rel:path.join(...m.split('.'))});
    deps.forEach(go);
})(entry);
const src=path.join(out,'src'),logs=path.join(out,'logs');
fs.mkdirSync(logs,{recursive:true});
for(const [m,j] of mods){
    const dest=path.join(src,j.rel+'.lean');
    fs.mkdirSync(path.dirname(dest),{recursive:true});
    if(!fs.existsSync(dest))fs.copyFileSync(j.f,dest);
    j.dest=dest;
    j.done=fs.existsSync(path.join(logs,m+'.build.ok'))&&(skipCheck||fs.existsSync(path.join(logs,m+'.check.ok')));
    if(j.done)j.state='done';
}
const lake=process.env.OGR_LEAN_DIR||'<repo>/lean';
const bin=path.join(os.homedir(),'.elan','toolchains','leanprover--lean4---v4.37.0-rc1','bin');
const env={...process.env,LEAN_NUM_THREADS:'1',LEAN_PATH:[src,path.join(lake,'.lake','build','lib','lean'),
    ...fs.readdirSync(path.join(lake,'.lake','packages')).map(p=>path.join(lake,'.lake','packages',p,'.lake','build','lib','lean'))].join(';')};
const stamp=()=>new Date().toISOString().slice(11,19);
let running=0,failed=false;
function runStage(exe,argv,logfile){
    return new Promise(res=>{
        const t0=Date.now(),o=fs.openSync(logfile,'w');
        const p=cp.spawn(path.join(bin,exe),argv,{env,stdio:['ignore',o,o]});
        try{os.setPriority(p.pid,os.constants.priority.PRIORITY_BELOW_NORMAL);}catch{}
        p.on('close',code=>{fs.closeSync(o);res({code,secs:(Date.now()-t0)/1000});});
    });
}
async function job(m,j){
    const b=await runStage('lean.exe',['-j1','-M4096','-o',j.dest.replace(/\.lean$/,'.olean'),j.dest],path.join(logs,m+'.build.log'));
    if(b.code)return {ok:false,msg:'build failed',b};
    fs.writeFileSync(path.join(logs,m+'.build.ok'),b.secs.toFixed(1)+'\n');
    let c={secs:0};
    if(!skipCheck){
        c=await runStage('leanchecker.exe',[m],path.join(logs,m+'.check.log'));
        if(c.code)return {ok:false,msg:'leanchecker failed',b,c};
        fs.writeFileSync(path.join(logs,m+'.check.ok'),c.secs.toFixed(1)+'\n');
    }
    return {ok:true,b,c};
}
function pump(){
    if(failed)return;
    for(const [m,j] of mods){
        if(running>=workers)break;
        if(j.state!=='wait'||!j.deps.every(d=>mods.get(d).state==='done'))continue;
        if(os.freemem()<5*2**30)break;
        j.state='run';++running;
        job(m,j).then(r=>{
            --running;j.state=r.ok?'done':'fail';
            const left=[...mods.values()].filter(x=>x.state==='wait'||x.state==='run').length;
            console.log(stamp(),j.state,m,r.ok?`build ${r.b.secs.toFixed(0)}s check ${r.c.secs.toFixed(0)}s`:r.msg,'| left',left);
            if(!r.ok)failed=true;
            if(left===0||(failed&&running===0))finish();else pump();
        });
    }
}
function finish(){
    const rows=[...mods].map(([m,j])=>{
        const so=crypto.createHash('sha256').update(fs.readFileSync(j.dest)).digest('hex');
        const ol=j.dest.replace(/\.lean$/,'.olean');
        return `${so} ${fs.existsSync(ol)?crypto.createHash('sha256').update(fs.readFileSync(ol)).digest('hex'):'-'} ${m}`;
    }).sort((a,b)=>a.split(' ')[2]<b.split(' ')[2]?-1:1);
    fs.writeFileSync(path.join(out,'clean-hashes.txt'),'# sha256(source) sha256(olean) module\n'+rows.join('\n')+'\n');
    console.log(stamp(),failed?'FAILED':`all ${mods.size} modules built${skipCheck?'':' and replayed'} from clean copy`);
    process.exit(failed?1:0);
}
setInterval(()=>pump(),20000);
console.log(stamp(),'modules',mods.size,'workers',workers);
if([...mods.values()].every(j=>j.state==='done'))finish();else pump();
