// Rewrite only the `import` header of chunk modules from the linear chain emitted by
// signed8/trees/shape.js to the real dependency graph (chunks that define a referenced stepN,
// plus C0 for `p`/`Required`). Bodies are untouched. Chunks below --keep stay chained.
// usage: node dagify.js Pure30L631 [keep=0]
'use strict';
const fs=require('node:fs'),path=require('node:path');
const [fam,keep='0']=process.argv.slice(2),dir=path.join(__dirname,'formal');
const files=fs.readdirSync(dir).filter(f=>f.startsWith(fam+'C')&&f.endsWith('.lean'))
    .sort((a,b)=>+a.match(/C(\d+)\.lean/)[1]-+b.match(/C(\d+)\.lean/)[1]);
const texts=files.map(f=>fs.readFileSync(path.join(dir,f),'utf8'));
const owner=new Map();
texts.forEach((t,i)=>{for(const m of t.matchAll(/^theorem step(\d+) /gm)) owner.set(m[1],i);});
const dag={};
texts.forEach((t,i)=>{
    const body=t.replace(/^(import .*\r?\n)+/,'');
    let imports;
    if(i===0) imports=t.match(/^(import .*\r?\n)+/)[0].trim().split('\n').map(s=>s.slice(7));
    else if(i<+keep) imports=[`${fam}C${i-1}`];
    else {
        const deps=new Set([0]);
        for(const m of body.matchAll(/\bstep(\d+)\b/g)) {
            const o=owner.get(m[1]);
            if(o===undefined) throw new Error('unresolved step'+m[1]+' in chunk '+i);
            if(o!==i) deps.add(o);
        }
        if(i<+keep) deps.add(i-1);
        imports=[...deps].sort((a,b)=>a-b).map(k=>`${fam}C${k}`);
    }
    dag[i]=imports;
    fs.writeFileSync(path.join(dir,files[i]),imports.map(x=>'import '+x).join('\n')+'\n'+body);
});
fs.writeFileSync(path.join(__dirname,`${fam}.dag.json`),JSON.stringify(dag));
const depth=[];for(let i=0;i<texts.length;++i)depth[i]=i?1+Math.max(...dag[i].map(x=>depth[+x.match(/C(\d+)$/)[1]]??0)):0;
console.log(fam,'chunks',texts.length,'critical path (chunks)',Math.max(...depth),'max imports',Math.max(...Object.values(dag).map(a=>a.length)));
