// Linux port of the device-head engine (the H200 host): a shim for the few Windows calls; the Windows build is unchanged
const fs = require('fs');
const f = __dirname + '/derive_gpu_d.js';
let d = fs.readFileSync(f, 'utf8');
if (d.includes('OGR_PORT_SHIM')) { console.log('already'); process.exit(0); }
const NLs = '\\n';   // the generator writes C++ through JS string literals
const shim = [
  '#define OGR_PORT_SHIM 1',
  '#ifdef _WIN32',
  '#include <windows.h>',
  '#define OGR_BELOW_NORMAL_THREAD() SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL)',
  '#else',
  '#include <unistd.h>',
  '#include <sys/resource.h>',
  '#include <sys/syscall.h>',
  '#define Sleep(ms) usleep((ms) * 1000)',
  '#define OGR_BELOW_NORMAL_THREAD() setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10)',
  '#endif'
].join(NLs);
const marker = "s = s.replace('// PHASE-2 TUNING COPY'";
const i = d.indexOf(marker);
if (i < 0) throw new Error('marker');
const code = "s = s.replace('#include <windows.h>', '" + shim + "');" + String.fromCharCode(10) +
  "s = s.split('SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);').join('OGR_BELOW_NORMAL_THREAD();');" + String.fromCharCode(10);
d = d.slice(0, i) + code + d.slice(i);
fs.writeFileSync(f, d);
console.log('ok');
