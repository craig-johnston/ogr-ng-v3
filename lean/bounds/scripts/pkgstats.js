// Packaging statistics against the limits in _internal/LEAPS_IN_BOUNDS.md (files, lines, bytes).
'use strict';
const fs=require('node:fs');
for(const f of process.argv.slice(2)) {
    const files=fs.readdirSync('formal').filter(x=>x.startsWith(f+'C')&&x.endsWith('.lean')&&/^[0-9]+$/.test(x.slice(f.length+1,-5)));
    let bytes=0,lines=0,max=0,maxf='',over=0,maxLine=0;
    for(const x of files){
        const t=fs.readFileSync('formal/'+x,'utf8'),l=t.split('\n');
        bytes+=Buffer.byteLength(t);lines+=l.length;
        if(l.length>max){max=l.length;maxf=x;}
        if(l.length>10000)++over;
        for(const s of l)maxLine=Math.max(maxLine,s.length);
    }
    console.log(f,'files',files.length,'bytes',bytes,'lines',lines,'max lines/file',max,maxf,'files>10000',over,'longest line',maxLine);
}
