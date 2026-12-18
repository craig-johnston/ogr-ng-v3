const fs = require('fs');
let s = fs.readFileSync(__dirname + '/colab.cpp', 'utf8');
s = s.replace('0x%08X\n", engine32', '0x%08X\\n", engine32');
s = s.replace('draws\n", J - diff', 'draws\\n", J - diff');
fs.writeFileSync(__dirname + '/colab.cpp', s);
