// node bake-surveys.cjs output.height run1.cache run2.cache [...]
// Only retain complete tiles measured identically on independent drives.
const fs = require('node:fs');
const [out, ...files] = process.argv.slice(2);
if (!out?.endsWith('.height') || files.length < 2) throw Error('Expected output.height and at least two caches');
const candidates = new Map(), runs = new Set();
const hash = (h, v) => Math.imul(h ^ v, 16777619) >>> 0;
for (const file of files) {
    const data = fs.readFileSync(file);
    const id = require('node:crypto').createHash('sha256').update(data).digest('hex');
    if (runs.has(id)) continue;
    runs.add(id);
    const seen = new Set();
    for (let i=0; i+900<=data.length; i+=900) {
        const row = data.subarray(i,i+894); // exclude padding and local checksum
        const key = row.subarray(0,12).toString('hex');
        let h=2166136261, complete=true;
        for (let j=12;j<894;j+=2) {
            const v=row.readUInt16LE(j), mm=v&32767;
            if (mm<1000 || mm>11000) { complete=false; break; }
            h=hash(h,v);
        }
        if (!complete || h!==data.readUInt32LE(i+896) || seen.has(key)) continue;
        seen.add(key);
        const record = candidates.get(key);
        if (!record) candidates.set(key,{row,count:1});
        else if (!record.row.equals(row)) record.conflict=true;
        else ++record.count;
    }
}
const rows=[...candidates.values()].filter(r=>r.count>=2 && !r.conflict).map(r=>r.row).sort(Buffer.compare);
if (!rows.length || rows.length>8192) throw Error('Invalid survey count');
const body=Buffer.concat(rows), header=Buffer.alloc(12);
header.write('STS1');
header.writeUInt32LE(rows.length,4);
header.writeUInt32LE(body.reduce(hash,2166136261),8);
fs.writeFileSync(out,Buffer.concat([header,body]));
console.log({tiles:rows.length, southLV:rows.filter(r=>r.readInt32LE(4)>=752 && r.readInt32LE(4)<=928).length,
    losSantos:rows.filter(r=>r.readInt32LE(4)<0).length});
