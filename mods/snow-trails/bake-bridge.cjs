// Bake model 12898 on the approach to the Red County bridge.
const fs=require('fs');
const img=fs.openSync('D:/SAMP Essential/models/gta3.img','r');
function read(offset,size){
    const b=Buffer.alloc(size);
    if(fs.readSync(img,b,0,size,offset)!==size) throw Error('Incomplete GTA archive');
    return b;
}
const dir=read(0,1000000);
let b;
for(let i=8;i<8+32*dir.readUInt32LE(4);i+=32){
    if(dir.toString('ascii',i+8,i+32).split('\0')[0].toLowerCase()==='cunte_roads69.dff')
        b=read(dir.readUInt32LE(i)*2048,dir.readUInt16LE(i+4)*2048);
}
fs.closeSync(img);
if(!b || b.readUInt32LE(213)!==207 || b.readUInt32LE(217)!==316) throw Error('Unexpected road model');
const median=[],faces=[];
for(let j=0;j<207;j++){
    const t=225+316*12+j*8;
    const tri=[0,2,6].map(k=>{
        const a=225+316*12+207*8+24+b.readUInt16LE(t+k)*12;
        return [1676.5859375+b.readFloatLE(a),-275.5078125+b.readFloatLE(a+4),37.2265625+b.readFloatLE(a+8)];
    });
    if(b.readUInt16LE(t+4)===1 && tri.every(p=>p[1]>-202)) median.push(tri);
    faces.push(tri);
}
if(median.length!==6) throw Error('Unexpected median');
const pts=median.flat(),x=Math.min(...pts.map(p=>p[0])),y=Math.min(...pts.map(p=>p[1]));
const shape=pts.map(p=>[p[0]-x,p[1]-y].map(v=>Math.round(v*100).toString(16).padStart(4,'0')).join('')).join('');
let hash=2166136261;
for(const c of shape) hash=Math.imul(hash^c.charCodeAt(0),16777619)>>>0;
const zone=[(x+5.077).toFixed(3),(y+39.858).toFixed(3),37.1,5.077,39.858,30,2,0,0,-.035,hash].join(',');
const data=Buffer.alloc(41*171*2);
let count=0;
for(let j=0;j<171;j++) for(let i=0;i<41;i++){
    const px=1655+i*.5,py=-205+j*.5;
    for(const [[a,d,h],[e,f,g],[k,l,m]] of faces){
        const det=(e-a)*(l-d)-(f-d)*(k-a);
        if(Math.abs(det)<.001) continue;
        const u=((px-a)*(l-d)-(py-d)*(k-a))/det,v=((py-d)*(e-a)-(px-a)*(f-d))/det;
        if(u<0||v<0||u+v>1) continue;
        const height=h+u*(g-h)+v*(m-h);
        data.writeUInt16LE(Math.round(height*1000),2*(j*41+i));
        count++;
        break;
    }
}
console.log(zone,hash+'='+shape,count);
if(process.argv.includes('--write')) fs.writeFileSync('D:/SAMP Essential/modloader/ASI mods (by moduri.ro)/SnowTrails/RC-12898.height',data);
