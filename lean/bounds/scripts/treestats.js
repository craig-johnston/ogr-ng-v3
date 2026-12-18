// Replay a discovery tree with signed8/trees/check.js and count what the Forces exporter (shape.js)
// can and cannot express. usage: node --max-old-space-size=12000 treestats.js <json> ...
'use strict';
const path=require('node:path');
const {read,replay}=require(path.resolve(__dirname,'..','signed8','trees','check.js'));
for(const f of process.argv.slice(2)) {
    const t0=Date.now(),doc=JSON.parse(read(f)),tags={},st={absentBranch:0,symBranch:0,absentAdv:0,maxd:0};
    const info=replay(doc,false,null,(id,s,v)=>{
        tags[v[0]]=(tags[v[0]]||0)+1;st.maxd=Math.max(st.maxd,s.d);
        if(v[0]==='b'){
            if(s.absent.length) ++st.absentBranch;
            if(id && s.g.every((x,k)=>x===s.g.at(-1-k))) ++st.symBranch;
        }
        if(v[0]==='a'&&s.absent.length) ++st.absentAdv;
    });
    console.log(path.basename(f),'n',doc.n,'T',doc.T,'complete',info.complete,'nodes',doc.nodes.length,'bank',doc.bank.length,JSON.stringify(tags),JSON.stringify(st),'s',((Date.now()-t0)/1000).toFixed(1));
}
