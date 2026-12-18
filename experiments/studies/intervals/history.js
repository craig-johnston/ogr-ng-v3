// Read-only census of the historical raw cuts and the original fixed-walk survey.
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {crc32} = require('node:zlib');
const assert = require('node:assert/strict');
os.setPriority(os.constants.priority.PRIORITY_BELOW_NORMAL);
const root = process.env.OGR_OLD || '<dnetc-client-base>/ogr';
const read = p => fs.readFileSync(path.join(root, p));
const lines = p => read(p).toString().trim().split(/\r?\n/);
const totals = [51704330884, 68250111896, 608204806619, 13243549797232, 833313582641245];
const sum = (a, f) => a.reduce((s, r) => s + f(r), 0);
const pct = x => (100 * x).toFixed(3);
const mass = a => sum(a, x => x.w);
function summary(a) {
    const total = mass(a);
    const q = p => {
        let w = 0;
        for (const x of a) if ((w += x.w) >= p * total) return x.p;
    };
    a.sort((x,y) => x.p - y.p);
    const qps = [q(.1), q(.5), q(.9)];
    a.sort((x,y) => y.w - x.w);
    return [a.length, a.filter(x => x.w > 0).length, total, ...qps,
        pct(mass(a.slice(0, Math.ceil(a.length / 100))) / total), pct(a[0].w / total),
        (total ** 2 / sum(a, x => x.w ** 2)).toFixed(1)];
}
console.log('exact: n stubs positive raw_nodes weighted_P10 P50 P90 top1%_share% max% ESS mass_g1<=5% max_stub witness_stub');
for (let n = 17; n <= 21; ++n) {
    const a = [];
    function add(stub, w, found) {
        const g = stub.split('/')[1].split('-').map(Number);
        a.push({g, stub, p:sum(g, x=>x), w, found});
    }
    if (n < 21) {
        const s = lines(`overnight_poc/fixtures/o${n}_manifest.txt`).map(l => l.split(' ')[1]);
        const c = read(`overnight_poc/checkpoints/o${n}_newgpu.ckpt`);
        assert.equal(c.subarray(0,15).toString(), 'OGR_V31_CKPT_01');
        assert.equal(c.length, 88 + 40 * s.length + 4);
        assert.equal(crc32(c.subarray(0,-4)), c.readUInt32LE(c.length-4));
        for (let i = 88; i < c.length-4; i += 40) {
            assert.equal(c[i+4], 0);
            add(s[c.readUInt32LE(i)], Number(c.readBigUInt64LE(i+8)), Number(c.readBigUInt64LE(i+16)));
        }
    } else {
        const d = 'dist_poc/o21_run/results';
        for (const f of fs.readdirSync(path.join(root,d)).filter(f => f.endsWith('.res'))) {
            for (const l of lines(path.join(d,f))) if (l.startsWith('S ')) {
                const [,stub,w,found] = l.split(' ');
                add(stub, +w, +found);
            }
        }
    }
    assert.equal(new Set(a.map(r=>r.stub)).size, a.length);
    assert.equal(mass(a), totals[n-17]);
    assert.equal(sum(a,x=>x.found), 1);
    console.log(n, ...summary(a), pct(mass(a.filter(x=>x.g[0]<=5))/mass(a)), a[0].stub, a.find(x=>x.found).stub);
}
console.log('survey: n split walks nonzero HT_sub_nodes weighted_P10 P50 P90 top1%_share% max% ESS compact% high_D32% upper% visited_unweighted max_sub');
const walks = lines('math_poc/survey_fixed_walks_v312.tsv').slice(1).map(l => l.split('\t').map(Number));
for (let n = 26; n <= 30; ++n) {
    const rows = walks.filter(r => r[0] === n);
    if (!rows.length) continue;
    const a = rows.map(r=>({p:r[8], w:r[14]/r[10]/rows.length, h:r[7], u:r[12]/rows.length, nodes:r[14]}));
    const upper = sum(a,x=>x.u);
    console.log(n, rows[0][1], ...summary(a), pct(mass(a.filter(x=>x.h<2))/mass(a)),
        pct(mass(a.filter(x=>x.h%2===1))/mass(a)), pct(upper/(mass(a)+upper)),
        sum(a,x=>x.nodes), Math.max(...a.map(x=>x.nodes)));
}
