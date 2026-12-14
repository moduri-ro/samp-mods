const north=process.argv.includes('--north')
let triangles=[];
const fs=require('fs'),f=fs.openSync('D:/SAMP Essential/models/gta3.img','r'),read=(pos,n)=>{let b=Buffer.alloc(n);fs.readSync(f,b,0,n,pos);return b},dir=read(0,1000000)
for(let i=8;i<8+32*dir.readUInt32LE(4);i+=32){
let name=dir.toString('ascii',i+8,i+32).split('\0')[0].toLowerCase()
if(north ? name!=='vgseedge25.dff' : !['vgseedge27.dff','vgsecoast08.dff'].includes(name))continue
let b=read(dir.readUInt32LE(i)*2048,dir.readUInt16LE(i+4)*2048),u=p=>b.readUInt32LE(p),v=p=>b.readFloatLE(p)

let [p,x,y,z]=north?[206,1922.414063,963.2265625,7.8515625]:name.includes('27')?[206,1884.703125,683.453125,-20]:[207,2119.09375,684.7109375,-15.5546875]
let nt=u(p+4),nv=u(p+8),t=p+16+nv*12,h=t+nt*8+24
for(let j=0;j<nt;j++,t+=8){
let tri=[0,2,6].map(k=>{let a=h+b.readUInt16LE(t+k)*12;return [v(a)+x,v(a+4)+y,v(a+8)+z]})
triangles.push(tri)
}}
function height(x,y){
let top=-100
for(let [[a,b,c],[d,e,f],[g,h,i]] of triangles){
let det=(d-a)*(h-b)-(e-b)*(g-a);if(Math.abs(det)<.01)continue
let u=((x-a)*(h-b)-(y-b)*(g-a))/det,w=((y-b)*(d-a)-(x-a)*(e-b))/det
if(u>=-1e-6&&w>=-1e-6&&u+w<=1.000001)top=Math.max(top,c+u*(f-c)+w*(i-c))
}return top}

// World-aligned 0.5 m samples. A zero is a request for a live collision probe.
const [x0,y0,width,rows]=north?[1817.5,863.5,403,36]:[1815,792,649,65]
const data=Buffer.alloc(width*rows*2)
let missing=0
for(let j=0;j<rows;j++)for(let i=0;i<width;i++){
    const z=height(x0+i*.5,y0+j*.5)
    if(z<5 || z>13){missing++;continue}
    data.writeUInt16LE(Math.round(z*1000),2*(j*width+i))
}
// Append the east slope. Leave the raised wall and off-mesh cells to live probes.
const east=Buffer.alloc(north?31*200*2:0)
if(north){
    let samples=0
    for(let j=0;j<200;j++)for(let i=0;i<31;i++){
        const z=height(2013+i*.5,863.5+j*.5)
        if(z<5 || z>9.9)continue
        east.writeUInt16LE(Math.round(z*1000),2*(j*31+i))
        samples++
    }
    console.log({samples})
    if(samples<4000)throw Error('Unexpected east slope coverage')
}
fs.closeSync(f)
console.log({missing,bytes:data.length})
if(missing>(north?36:3000))throw Error('Unexpected LV coverage')
const file=north?'LV-8469.height':'LV-grid.height'
fs.writeFileSync('D:/SAMP Essential/modloader/ASI mods (by moduri.ro)/SnowTrails/'+file,Buffer.concat([data,east]))
