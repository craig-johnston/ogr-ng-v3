// Obtain integer weights from the old LN cutting-plane solver, without running its CLI.
// The floating solver is only a candidate generator. Check the integer certificates separately.
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const assert = require('node:assert/strict');
const {createRequire} = require('node:module');
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const old = process.env.OGR_OLD || '<dnetc-client-base>/ogr';
const file = path.join(old,'novel_poc/n2_bounds/ln_lp.js');
const use = createRequire(file);
const code = fs.readFileSync(file,'utf8').split('function rebuildCsv')[0]
    .replace('if (!plus) rhs = m * (m + 1) / 2;',`if (!plus) rhs = m * (m + 1) / 2 +
        (G.length ? G[1]*Math.max(0,m-G[0]+G[1]) : 0);`)
    .replace('return { variant, value,', `return { E, rows, y:lastSol.rowDual, variant, value,`);
const solve = new Function('require',code+'\nreturn solveVariant;')(use);

async function main() {
    const highs = await use('highs')();
    const small=process.argv.includes('--small');
    const holes=process.argv.includes('--holes');
    const txt=[];
    for(const n of small?Array.from({length:25},(_,i)=>4+i):[29,30]) {
        function weights(miss) {
            const {E,rows,y}=solve(highs,n,miss,'LN',Infinity,()=>{});
            const c=E.map(()=>0);
            rows.forEach(({T},i)=>{for(const id of T) c[id]+=y[i];});
            return {c,E};
        }
        if(holes) {
            for(const [i,m] of [16,32,64,96,128,160,192].entries()) {
                const guess=(n===29?[4,5,8,12,21,35,55]:[6,7,9,14,22,35,54])[i];
                for(const h of [guess,Math.ceil(guess*.83)]) {
                    const {c}=weights([m,h]);
                    txt.push([n,m,h,...c.map(x=>Math.max(0,Math.round(1000000*x)))].join(' '));
                }
            }
            continue;
        }
        const {c,E}=weights([]);
        let K=1;
        while(K<1000000 && c.some(x=>Math.abs(K*x-Math.round(K*x))>1e-7)) ++K;
        assert(K<1000000);
        if(small) console.log(n,K);
        txt.push(n+' '+K);
        for(let i=1;i<n;++i) {
            const a=E.flatMap((e,id)=>e.i===i?[Math.round(K*c[id])]:[]);
            assert.equal(a.length,n-i);
            txt.push(a.join(' '));
        }
    }
    fs.writeFileSync(path.join(__dirname,holes?'holes.cert':small?'small.cert':'dual.cert'),txt.join('\n')+'\n');
}
main().catch(e=>{console.error(e);process.exitCode=1;});
