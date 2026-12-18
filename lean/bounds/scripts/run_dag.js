// Parallel scheduler over a module DAG (<Family>.dag.json from regroup.js). Each job calls the
// existing run_chunks.ps1 for one module (so cost recording is shared), starts a module only when
// all its imports have finished with exit 0, keeps at most --workers jobs and refuses to start a
// job when free RAM < --minfree-gb.  Stops launching on the first failure.
// logs/workers.txt (optional) overrides --workers on every scheduling pass.
// usage: node run_dag.js --workers 8 Pure30L631 Pure29L586
'use strict';
const cp=require('node:child_process'),fs=require('node:fs'),os=require('node:os'),path=require('node:path');
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const args=process.argv.slice(2);let workers=8,minfree=5;const fams=[];
for(let i=0;i<args.length;++i){if(args[i]==='--workers')workers=+args[++i];else if(args[i]==='--minfree-gb')minfree=+args[++i];else fams.push(args[i]);}
const jobs=[];
for(const f of fams){
    const {dag}=JSON.parse(fs.readFileSync(path.join(__dirname,f+'.dag.json'),'utf8'));
    for(const [i,imps] of Object.entries(dag)) {
        const name=`${f}C${i}`;
        jobs.push({f,i:+i,name,deps:imps.filter(x=>x.startsWith(f+'C')),state:fs.existsSync(path.join(__dirname,'logs',name+'.cost'))&&fs.existsSync(path.join(__dirname,'formal',name+'.olean'))?'done':'wait'});
    }
}
const byName=new Map(jobs.map(j=>[j.name,j]));
let running=0,failed=false;
const stamp=()=>new Date().toISOString().slice(11,19);
function pump(){
    if(failed) return;
    try{const w=+fs.readFileSync(path.join(__dirname,"logs","workers.txt"),"utf8");if(w>=0)workers=w;}catch{}
    for(const j of jobs) {
        if(running>=workers) break;
        if(j.state!=='wait'||!j.deps.every(d=>byName.get(d).state==='done')) continue;
        if(os.freemem()<minfree*2**30){break;}
        j.state='run';++running;
        const p=cp.spawn('powershell',['-NoProfile','-ExecutionPolicy','Bypass','-File',path.join(__dirname,'run_chunks.ps1'),
            '-Family',j.f,'-First',j.i,'-Last',j.i,'-Mask','0'],{env:{...process.env,NOCSV:'1'},stdio:['ignore','pipe','pipe']});
        let o='';p.stdout.on('data',d=>o+=d);p.stderr.on('data',d=>o+=d);
        p.on('close',code=>{
            --running;j.state=code===0?'done':'fail';
            const left=jobs.filter(x=>x.state==='wait'||x.state==='run').length;
            console.log(stamp(),j.state,j.name,o.trim().split('\n').pop(),'| running',running,'left',left);
            if(code) {failed=true;console.log(o);}
            if(left===0||(failed&&running===0)) finish(); else pump();
        });
    }
    if(running===0&&!failed&&jobs.some(j=>j.state==='wait')) setTimeout(pump,15000);
}
function finish(){console.log(stamp(),'finished',failed?'WITH FAILURE':'ok');process.exit(failed?1:0);}
setInterval(()=>{if(!failed)pump();},20000);
if(jobs.every(j=>j.state==='done')) finish(); else pump();
