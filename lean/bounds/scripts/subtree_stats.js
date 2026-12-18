// Read-only: size and open leaves of the pure-tree subtree below each retained Tail row.
'use strict';
const path=require('node:path');
const S=path.resolve(__dirname,'..','signed8','trees');
const {read,replay}=require(path.join(S,'check.js'));
const {cases}=require(path.join(S,'top.js'));
for(const n of [20,24]) {
    const {T,states}=[...cases()].find(c=>c.n===n),cut=states[0].d,keep=n===20?[1,11]:[1,5];
    const doc=JSON.parse(read(`shift-${n}-${T}-40000-45.json`)),st=new Map();
    replay(doc,true,null,(id,s,v)=>{st.set(id,{s,v});});
    for(const k of keep) {
        const want=states[k].g.join();let root=null;
        for(const [id,{s}] of st) if(s.d===cut && !s.absent.length && s.g.join()===want) root=id;
        const sub=(id,a={n:0,open:0,dual:0,x:0,a:0,b:0})=>{
            a.n++;const [t,j]=doc.nodes[id];a[t==='?'?'open':t]++;
            if(t==='a') sub(j,a);
            else if(t==='b'){const s=st.get(id).s,sym=s.g.every((v,i)=>v===s.g.at(-1-i));
                let q=j;sub(q++,a);for(let i=0;i<s.g.length;i++) if(!s.g[i]&&(!sym||2*i<=doc.n-2)) sub(q++,a);}
            return a;};
        const a=sub(root);a.dual=a.d;
        console.log(n,T,'row',k,'cut',cut,'g',states[k].g.join(','),'root',root,JSON.stringify(a));
    }
}
