// This verifier depends on no LP solver. Each test uses a nonnegative price on each
// pair. Only rank, price, and gcd of the elementary gap loads of that rank set matter.
const fs=require('node:fs');
const path=require('node:path');
const os=require('node:os');
const assert=require('node:assert/strict');
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const read=f=>fs.readFileSync(path.join(__dirname,f),'utf8').trim();
const nums=s=>s.split(/\s+/).map(Number);
const gcd=(a,b)=>b?gcd(b,a%b):a;
const limits=[16,32,64,96,128,160,192];
const bank={};
function add(n,c,rootK) {
    assert(Number.isInteger(n) && n>=4 && n<=30 && c.length===n*(n-1)/2);
    assert(c.every(x=>Number.isInteger(x) && x>=0 && x<=1000001));
    const E=[],loads=Array(n-1).fill(0),occ=loads.slice(),layers=[];
    for(let i=0;i<n;++i) for(let j=i+1;j<n;++j) {
        const w=c[E.length];
        E.push({i,j,w});
        for(let a=i;a<j;++a) loads[a]+=w;
    }
    const K=Math.max(...loads);
    assert(K>0);
    if(rootK!==undefined) assert(loads.every(x=>x===rootK));
    E.sort((a,b)=>b.w-a.w);
    for(let s=0;s<E.length;++s) {
        const {i,j,w}=E[s];
        for(let a=i;a<j;++a) ++occ[a];
        const delta=w-(E[s+1]?.w||0);
        if(delta) layers.push({t:s+1,delta,g:occ.reduce(gcd)});
    }
    function lower(m,h,round=true) {
        let v=0;
        for(const {t,delta,g} of layers) {
            const a=t*(t+1)/2+h*Math.max(0,t-m+h);
            v+=delta*(round?a+(g-a%g)%g:a);
        }
        assert(Number.isSafeInteger(v));
        return v;
    }
    (bank[n]??=[]).push({K,layers,lower});
}
for(const f of ['small.cert','dual.cert']) {
    const a=nums(read(f));
    while(a.length) {
        const n=a.shift(),K=a.shift();
        add(n,a.splice(0,n*(n-1)/2),K);
    }
}
for(const line of read('holes.cert').split(/\r?\n/)) {
    const [n,,, ...w]=nums(line);
    add(n,w);
}
function test(n,L,m,h,rootOnly=false) {
    const rows=rootOnly?bank[n].slice(0,1):bank[n];
    return rows.some(({K,lower})=>lower(m,h)>K*L);
}
function stats(n,L,one=false) {
    let f=0;
    while(f<L && test(n,L,f+1,1,one)) ++f;
    const counts=limits.map(m=>{
        let a=0,b=m+1;
        while(a+1<b) {
            const p=Math.floor((a+b)/2);
            if(test(n,L,m,p,one)) b=p; else a=p;
        }
        return a;
    });
    return [f,...counts];
}
const out=[['n','T','force_through',...limits.map(x=>'holes_'+x)].join(',')];
for(const n of [29,30]) {
    const r=bank[n][0];
    console.log('order',n,'load',r.K,'base',r.lower(0,0,false),'rounded',r.lower(0,0),
        'layers t:delta:gcd',r.layers.map(x=>[x.t,x.delta,x.g].join(':')).join(' '));
    for(let L=n===29?587:631;L<=(n===29?623:680);++L) {
        const row=stats(n,L);
        if([587,588,590,622,623,631,635,679,680].includes(L))
            console.log('T',L,'root',stats(n,L,true).join(' '),'all',row.join(' '));
        out.push([n,L,...row].join(','));
    }
}
const base=process.env.OGR_OLD||'<dnetc-client-base>/ogr';
const optimal=fs.readFileSync(path.join(base,'novel_poc/data/optimal_rulers.txt'),'utf8')
    .trim().split(/\r?\n/).filter(l=>l && !l.startsWith('#')).map(nums);
const refs=read('walks.inc').split('rulers = {')[1].match(/\{[\d, ]+\}/g).map(s=>JSON.parse(s.replace('{','[').replace('}',']')));
const orders=new Set();
let checks=0;
for(const x of [...optimal,...refs]) {
    const n=x.length,L=x.at(-1);
    if(n<4) continue;
    orders.add(n);
    const D=new Set();
    for(let j=1;j<n;++j) for(let i=0;i<j;++i) D.add(x[j]-x[i]);
    assert.equal(D.size,n*(n-1)/2);
    let missing=0;
    for(let m=1;m<=L;++m) {
        if(!D.has(m)) ++missing;
        assert(!test(n,L,m,missing));
        ++checks;
    }
}
assert.equal(orders.size,27);
console.log('witness histogram checks',checks,'PASS');
fs.writeFileSync(path.join(__dirname,'coverage.csv'),out.join('\n')+'\n');
