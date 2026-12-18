// per-stub task buffers are persistent (the vectors were re-allocated and grown by doubling in every batch, which serialises on the heap)
const fs = require('fs');
const f = __dirname + '/derive_gpu_t.js';
let d = fs.readFileSync(f, 'utf8');
const bs = String.fromCharCode(92) + 'n';   // the two characters backslash n, as stored inside the generator's string literals
const a = 'std::vector<std::vector<GpuSubTask>> loc(act.size());' + bs + '                        fork_pool.run((int)act.size(), [&](int i) { pool[act[i]].streamer.next_batch(loc[i], per); });' + bs + '                        for (auto& v : loc) host_batch.insert(host_batch.end(), v.begin(), v.end());';
if (!d.includes(a)) throw new Error('anchor');
const b = 'for (int k : act) { auto& v = loc_pool[k]; v.clear(); if (v.capacity() < per + 8) v.reserve(per + 8); }' + bs + '                        fork_pool.run((int)act.size(), [&](int i) { pool[act[i]].streamer.next_batch(loc_pool[act[i]], per); });' + bs + '                        for (int k : act) { auto& v = loc_pool[k]; host_batch.insert(host_batch.end(), v.begin(), v.end()); }';
d = d.replace(a, b);
const c = 'HostForkPool fork_pool; fork_pool.start(host_threads - 1);';
if (!d.includes(c)) throw new Error('anchor2');
d = d.replace(c, c + ' std::vector<std::vector<GpuSubTask>> loc_pool(MAX_ACTIVE_STUBS);');
fs.writeFileSync(f, d);
console.log('ok');
