// Thin wrapper: re-use signed8/trees/shape.js `render` (the chunked emitter) for a
// pure shifted tree, but write the modules into lean9/formal instead of signed8.
// Gap named: shape.js has no output-directory option and signed8 must stay byte-identical.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const T8=path.resolve(__dirname,'..','signed8','trees');
const OUT=path.join(__dirname,'formal');
const {read,replay}=require(path.join(T8,'check.js'));
const {render}=require(path.join(T8,'shape.js'));
const w=fs.writeFileSync,r=fs.readFileSync,SRC=path.join(T8,'formal')+path.sep;
const redir=f=>typeof f==='string'&&f.startsWith(SRC)?path.join(OUT,path.basename(f)):f;
fs.writeFileSync=(f,...a)=>w(redir(f),...a);
fs.readFileSync=(f,...a)=>r(redir(f),...a);
const mode=process.argv[2].replace(/^--/,''),keys=process.argv.slice(3);
assert(['emit','check','plan'].includes(mode) && keys.length);
for(const key of keys) {
    const out=[],doc=JSON.parse(read(key));
    assert(replay(doc,false,null,(id,s,v)=>out[id]={s,v}).complete);
    render(doc,out,{name:`Pure${doc.n}L${doc.T+1}`,mode});
}
