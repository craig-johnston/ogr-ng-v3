// Run compile1.ps1 for a list of independent modules with N workers; append "module exit wall cpu peak" lines.
// usage: node run_list.js <out file> <workers> <memMB> mod1 mod2 ...
'use strict';
const {spawn}=require('node:child_process');const fs=require('node:fs');
const [out,wS,mem,...mods]=process.argv.slice(2),W=+wS;
const done=new Set(fs.existsSync(out)?fs.readFileSync(out,'utf8').split('\n').filter(l=>/ exit=0 /.test(l)).map(l=>l.split(' ')[0]):[]);
const todo=mods.filter(m=>!done.has(m));let running=0;
function pump(){
    while(running<W&&todo.length){
        const m=todo.shift();++running;
        const p=spawn('powershell',['-NoProfile','-ExecutionPolicy','Bypass','-File',require('node:path').join(__dirname,'compile1.ps1'),m,'-MaxMB',mem,'-LeanM',mem],{stdio:['ignore','pipe','pipe']});
        let o='';p.stdout.on('data',d=>o+=d);p.stderr.on('data',d=>o+=d);
        p.on('close',()=>{
            const l=o.split('\n').filter(x=>/^exit=/.test(x)).pop()||'exit=? ';
            fs.appendFileSync(out,`${m} ${l.trim()}\n`);--running;console.log(m,l.trim());pump();
        });
    }
}
pump();
