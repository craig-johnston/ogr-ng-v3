// Discovery only (Lean is the checker). Pure shifted search from an INTERIOR state (g,d,[]) of an
// existing pure tree, re-using that tree's dual bank. Same node rules and child layout as
// signed8/trees/shift.js `tree`; gap named: `tree` can only start at the root.
// usage: node sub_tree.js n:T:docfile:cap:depth:d:g1,g2,...   -> lean9/sub/sub-<n>-<T>-<d>-<hash>-<cap>.json
'use strict';
const fs=require('node:fs'),os=require('node:os'),path=require('node:path'),crypto=require('node:crypto');
const S=path.resolve(__dirname,'..','signed8','trees');
const {init,board,tryBank,fit,children,loadHighs}=require(path.join(S,'shift.js'));
const {read}=require(path.join(S,'check.js'));
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const gcd=(x,y)=>y?gcd(y,x%y):x;
function tree(h,doc,cap,depth,d0,g0) {
    const {n,T}=doc,c=init(n,T);
    c.window=cap>9000;
    for(const w of doc.bank) {
        const k=w.join(':');
        if(!c.keys.has(k)) {
            const pos=w.map((v,r)=>r).filter(r=>w[r]>0).sort((a,b)=>w[b]-w[a]);
            c.keys.set(k,c.bank.length);c.bank.push({w,pos});
        }
    }
    const Q=[[g0,d0,[],0]],nodes=[],counts=[],examples=[];
    for(let id=0;id<Q.length;++id) {
        const [g,d,ex,seed]=Q[id],s=board(c,g,d,ex);
        const hist=counts[d-1]??={};
        const emit=(...v)=>{nodes.push(v);hist[v[0]]=(hist[v[0]]||0)+1;};
        if(s.collision) {emit('x');continue;}
        const old=tryBank(c,s,seed);
        if(old>=0) {emit('d',old);continue;}
        const z=fit(h,c,s,seed);
        if(z.index>=0) {emit('d',z.index);continue;}
        const part=children(c,s);
        if(d>depth || Q.length+part.length>cap) {
            emit('?');
            if(examples.length<4) examples.push({id,d,g,lower:z.lower});
            continue;
        }
        emit(part.length===1?'a':'b',Q.length);
        for(const a of part) Q.push([...a,seed]);
    }
    const many=counts.reduce((z,r)=>z+(r['?']||0),0);
    console.log(many?'PARTIAL':'CLOSED',n,T,'d',d0,'nodes',nodes.length,'unresolved',many,'bank',c.bank.length,'LPs',c.lps);
    if(many) console.log('first residuals',JSON.stringify(examples));
    return {n,T,root:{g:g0,d:d0},bank:c.bank.map(r=>r.w),nodes};
}
if(require.main===module) (async()=>{
    const h=await loadHighs();
    fs.mkdirSync(path.join(__dirname,'sub'),{recursive:true});
    for(const arg of process.argv.slice(2)) {
        const [n,T,file,cap,depth,d,gs]=arg.split(':'),g=gs.split(',').map(Number);
        const doc=JSON.parse(read(file));
        const cert=tree(h,doc,+cap,+depth,+d,g);
        const key=crypto.createHash('sha256').update(gs).digest('hex').slice(0,8);
        fs.writeFileSync(path.join(__dirname,'sub',`sub-${n}-${T}-${d}-${key}-${cap}.json`),JSON.stringify(cert)+'\n',{flag:'wx'});
    }
})().catch(e=>{console.error(e);process.exitCode=1;});
module.exports={tree};
