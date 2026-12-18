const fs=require('fs');
const x0=1984*2,y0=928*2,w=321,h=1793;
const grid=new Uint16Array(w*h),conflicts=new Uint8Array(w*h);
for(const file of process.argv.slice(3)){
 const b=fs.readFileSync(file);let good=0,bad=0;
 for(let p=0;p+900<=b.length;p+=900){
 const x=b.readInt32LE(p),y=b.readInt32LE(p+4),l=b.readInt32LE(p+8);
 if(x<1976||x>2144||y<920||y>1824||x%8||y%8||l<28||l>58)continue;
 let hash=2166136261;
 for(let k=0;k<441;k++)hash=Math.imul(hash^b.readUInt16LE(p+12+k*2),16777619)>>>0;
 if(hash!==b.readUInt32LE(p+896)){bad++;continue}
 good++;
 for(let k=0;k<441;k++){
 const i=x*2+k%21-2-x0,j=y*2+Math.floor(k/21)-2-y0;
 if(i<0||j<0||i>=w||j>=h)continue;
 const v=b.readUInt16LE(p+12+2*k),z=l*250+(v&32767)-6000;
 if(!v||z<6000||z>11000)continue;
 const at=i+w*j;
 if(grid[at] && Math.abs(z-(grid[at]&32767))>250) conflicts[at]=1;
 if(!grid[at])grid[at]=z|(v&32768);
 }
 }
 console.log(good,bad)
}
let total=0,lane=0,valid=0,hash=2166136261;
for(let i=0;i<grid.length;i++){
 if(conflicts[i])grid[i]=0;
 if(grid[i])total++;
 const x=(x0+i%w)/2,y=(y0+Math.floor(i/w))/2;
 if(x>=2036&&x<=2079&&y<=1704){lane++;if(grid[i])valid++}
 hash=Math.imul(hash^grid[i],16777619)>>>0;
}
console.log({total,valid,lane,hash});
if(valid<lane*.9)throw Error('Insufficient coverage');
const header=Buffer.alloc(8);
header.write('LVS1');header.writeUInt32LE(hash,4);
fs.writeFileSync(process.argv[2],Buffer.concat([header,Buffer.from(grid.buffer)]))
