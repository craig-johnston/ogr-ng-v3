const fs=require('node:fs');
const path=require('node:path');
const {n,L,rows}=JSON.parse(fs.readFileSync(path.join(__dirname,process.argv[2]),'utf8'));
const lines=[];
for(let k=0;k<rows.length;++k) for(const w of rows[k]||[]) lines.push([k,w.length,...w].join(' '));
fs.writeFileSync(path.join(__dirname,`extra-${n}-${L}.cert`),[`${n} ${L} ${lines.length}`,...lines,''].join('\n'));
