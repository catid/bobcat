// Bobcat 1.0
const fs=require('node:fs');
const mod=new WebAssembly.Module(fs.readFileSync(process.argv[2]));
if(WebAssembly.Module.imports(mod).length)throw Error('Unexpected imports');
const api=new WebAssembly.Instance(mod).exports;
const ptr=api.probe_log();
for(let i=0;i<api.shape_count();i++){
    if(process.argv[3]==='measure'){
        api.prepare(i,8,3);
        const [n,k]=new Uint32Array(api.memory.buffer,ptr,2);
        api.measure(4);
        const times=[],count=Math.max(1,Math.min(256,Math.floor(4096/n)));
        for(let j=0;j<21;j++){
            const start=process.hrtime.bigint();
            api.measure(count);
            times.push(Number((process.hrtime.bigint()-start)/BigInt(count)));
        }
        times.sort((a,b)=>a-b);
        console.log([n,k,times[10],times[20]].join(','));
    }else for(let mode=0;mode<6;mode++){
        console.error(i,mode);
        const len=api.transcript(i,8,mode);
        fs.writeFileSync(1,Buffer.from(api.memory.buffer,ptr,len));
    }
}
