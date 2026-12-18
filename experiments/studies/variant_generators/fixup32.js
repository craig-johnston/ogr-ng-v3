const fs = require('fs');
const f = __dirname + '/derive_gpu_t.js';
let d = fs.readFileSync(f, 'utf8');
const a = "'#include <thread>\\n#include <mutex>";
if (!d.includes(a)) throw new Error('anchor');
if (!d.includes('immintrin')) d = d.replace(a, "'#include <thread>\\n#include <immintrin.h>\\n#include <mutex>");
fs.writeFileSync(f, d);
console.log('ok');
