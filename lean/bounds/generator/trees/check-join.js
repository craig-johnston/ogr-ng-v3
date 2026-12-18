// Proof side of the cutover. No oracle, LP library, or list of states
// supplied by the placement code. A verified frontier is not a closed tree.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const {spawnSync}=require('node:child_process');
const {read,replay,valid}=require('./check.js');

function prefix(key) {
    assert(/^\d+-\d+-\d+$/.test(key));
    const [n,T,cut]=key.split('-').map(Number);
    const root='join-'+key,doc=JSON.parse(read(root+'.json'));
    assert.equal(doc.n,n);assert.equal(doc.T,T);
    const rows=read(root+'.jobs').split('\n');
    assert.equal(rows.pop(),'');
    const header=rows.shift();
    assert.equal(header,`${n} ${T} ${rows.length}`);
    let count=0;
    const info=replay(doc,false,(_,id,s,v)=>{
        if(v[0]!=='h') return false;
        assert.equal(v.length,3);
        assert.equal(v[1],count);
        assert(valid(v[2],doc.bank.length-1));
        const w=doc.bank[v[2]];
        assert(w.length===s.pairs.length && w.every(x=>valid(x,1000000)));
        assert(s.d<=cut && s.g.every(x=>valid(x,s.d-1)));
        // Every earlier absent label is inferable from the state. A
        // placement must reserve the other small labels as already spent.
        for(let d=1;d<s.d;++d) assert(s.occupied.has(d));
        assert.equal(rows[count++],[id,s.d,...s.g,...w].join(' '));
        return true;
    });
    assert(count>0 && count===rows.length && count===info.counts.h);
    if(info.base<T) {
        assert(n===21 && T===288 && info.base===287);
        const prev=replay(JSON.parse(read('shift-21-287-2000-12.json')));
        assert(prev.complete && prev.n===21 && prev.T===287);
    }
    return {n,T,cut,delegated:count,above:info.size-count,base:info.base};
}

function prove(key,program,params) {
    const f=prefix(key),net=program==='net';
    const exe=(net?process.env.NET_CHECKER:process.env.FUSE_CHECKER) ||
        path.join(__dirname,(net?'net5':'fuse')+(process.platform==='win32'?'.exe':''));
    const p=spawnSync(exe,[path.join(__dirname,'join-'+key+'.jobs'),...params],{
        cwd:__dirname,encoding:'utf8',maxBuffer:4*1024*1024
    });
    if(p.error) throw p.error;
    process.stdout.write(p.stdout);process.stderr.write(p.stderr);
    assert.equal(p.status,0);
    const last=p.stdout.trim().split(/\r?\n/).at(-1);
    const m=last.match(/^PASS (\d+) (\d+) .*processed (\d+)\/(\d+) open 0 nodes (\d+) .*controls 2$/);
    assert(m,'unproved reservation frontier');
    assert.deepEqual(m.slice(1,5).map(Number),[f.n,f.T,f.delegated,f.delegated]);
    const below=Number(m[5]);
    assert(Number.isSafeInteger(below) && below>=f.delegated);
    console.log('CLOSED exact',key,'above',f.above,'including frontier',below,'total',below+f.above);
}
if(require.main===module) {
    const [mode,...args]=process.argv.slice(2);
    if(mode==='--prefix') {
        const names=args.length?args:fs.readdirSync(__dirname).filter(s=>/^join-.*\.jobs$/.test(s))
            .map(s=>s.slice(5,-5));
        assert(names.length);
        for(const k of names) console.log('FRONTIER ONLY',k,JSON.stringify(prefix(k)));
    } else {
        assert(mode==='fuse' || mode==='net');
        assert(args.length && args.slice(1).every(v=>/^\d+$/.test(v)));
        prove(args[0],mode,args.slice(1));
    }
}
module.exports={prefix};
