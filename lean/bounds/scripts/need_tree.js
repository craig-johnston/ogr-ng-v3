// Discovery only (Lean is the checker). Same search as signed8/trees/shift.js `tree`, but every
// label d <= R that no fixed interval supplies MUST be a gap, because the Lean modules
// Exact<n>T<T>.required prove "every distance 1..R occurs" for all spans <= T.  So the
// "label d absent" child is closed by that fact and only the gap-position children are searched.
// Gap named: shift.js has no way to take compulsory labels as a premise (its `children` is private).
// Node tags: d (priced dual), x (collision), a (advance), b (branch; first child is the absent
// child, emitted as tag 'n' when d <= R), '?' (open, only if capped).
// usage: node need_tree.js n:T:R:cap:depth ...    -> lean9/need/need-<n>-<T>-<R>-<cap>.json
'use strict';
const fs=require('node:fs'),os=require('node:os'),path=require('node:path');
const S=path.resolve(__dirname,'..','signed8','trees');
const {init,board,tryBank,fit,loadHighs}=require(path.join(S,'shift.js'));
os.setPriority(os.constants.priority.PRIORITY_LOW);

function tree(h,n,T,R,cap,depth) {
    const c=init(n,T);
    c.window=cap>9000;
    const Q=[[Array(n-1).fill(0),1,[],0]],nodes=[],counts=[],examples=[];
    for(let id=0;id<Q.length;++id) {
        const [g,d,ex,seed,pre]=Q[id],s=board(c,g,d,ex);
        const hist=counts[d-1]??={};
        const emit=(...v)=>{nodes.push(v);hist[v[0]]=(hist[v[0]]||0)+1;};
        if(pre) {emit('n');continue;}
        if(s.collision) {emit('x');continue;}
        const old=tryBank(c,s,seed);
        if(old>=0) {emit('d',old);continue;}
        const z=fit(h,c,s,seed);
        if(z.index>=0) {emit('d',z.index);continue;}
        const occupied=s.used.has(s.d);
        const part=[];
        if(occupied) part.push([s.g,s.d+1,s.ex,seed]);
        else {
            const sym=s.g.every((v,k)=>v===s.g.at(-1-k));
            part.push([s.g,s.d+1,[s.d,...s.ex],seed,s.d<=R]);
            for(let k=0;k<s.g.length;++k) if(!s.g[k] && (!sym || 2*k<=c.n-2)) {
                const u=s.g.slice();u[k]=s.d;part.push([u,s.d+1,s.ex,seed]);
            }
        }
        if(d>depth || Q.length+part.length>cap) {
            emit('?');
            if(examples.length<4) examples.push({id,d,g,ex,lower:z.lower});
            continue;
        }
        emit(occupied?'a':'b',Q.length);
        for(const a of part) Q.push(a);
    }
    const many=counts.reduce((z,r)=>z+(r['?']||0),0);
    console.log(many?'PARTIAL':'CLOSED',n,T,'need',R,'nodes',nodes.length,'unresolved',many,
        'bank',c.bank.length,'LPs',c.lps,'by d',JSON.stringify(counts));
    if(many) console.log('first residuals',JSON.stringify(examples));
    return {n,T,need:R,bank:c.bank.map(r=>r.w),nodes};
}
if(require.main===module) (async()=>{
    const h=await loadHighs();
    fs.mkdirSync(path.join(__dirname,'need'),{recursive:true});
    for(const arg of process.argv.slice(2)) {
        const [n,T,R,cap,depth]=arg.split(':').map(Number);
        const cert=tree(h,n,T,R,cap,depth);
        fs.writeFileSync(path.join(__dirname,'need',`need-${n}-${T}-${R}-${cap}.json`),JSON.stringify(cert)+'\n',{flag:'wx'});
    }
})().catch(e=>{console.error(e);process.exitCode=1;});
module.exports={tree};
