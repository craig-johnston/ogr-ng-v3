const fs = require('fs');
const f = __dirname + '/derive_gpu_d.js';
let d = fs.readFileSync(f, 'utf8');
if (d.includes('MOVEFILE_REPLACE_EXISTING')) { console.log('already'); process.exit(0); }
const a = "'#define Sleep(ms) usleep((ms) * 1000)',";
if (!d.includes(a)) throw new Error('anchor');
d = d.replace(a, a + "\n  '#define _fileno fileno',\n  '#define _commit fsync',\n  '#define _ftelli64 ftello',\n  '#define MOVEFILE_REPLACE_EXISTING 1',\n  '#define MOVEFILE_WRITE_THROUGH 2',\n  'static inline int MoveFileExA(const char* a, const char* b, int) { return std::rename(a, b) == 0; }',");
fs.writeFileSync(f, d);
console.log('ok');
