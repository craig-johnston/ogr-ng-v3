const fs = require('fs');
const f = __dirname + '/derive_gpu_t.js';
let d = fs.readFileSync(f, 'utf8');
const bs = String.fromCharCode(92) + 'n';
const a = 'fork_pool.run((int)act.size(), [&](int i) { pool[act[i]].streamer.next_batch(loc_pool[act[i]], per); });';
if (!d.includes(a)) throw new Error('anchor');
if (!d.includes('split_cpu_ns')) {
  d = d.replace(a, 'fork_pool.run((int)act.size(), [&](int i) { const auto q0 = std::chrono::steady_clock::now(); pool[act[i]].streamer.next_batch(loc_pool[act[i]], per); split_cpu_ns.fetch_add((long long)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - q0).count()); });');
  const c = 'HostForkPool fork_pool; fork_pool.start(host_threads - 1);';
  d = d.replace(c, c + ' std::atomic<long long> split_cpu_ns{0};');
  d = d.replace('fill_ms=%.1f split_ms=%.1f kern_wall_ms=%.1f' + bs, 'fill_ms=%.1f split_ms=%.1f kern_wall_ms=%.1f split_cpu_ms=%.1f' + bs);
  d = d.replace('met.active_blks_sm, t_fill_ms, t_split_ms, t_kern_ms);', 'met.active_blks_sm, t_fill_ms, t_split_ms, t_kern_ms, split_cpu_ns.load() / 1e6);');
}
fs.writeFileSync(f, d);
console.log('ok');
