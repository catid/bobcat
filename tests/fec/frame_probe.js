// Bobcat 1.0
const fs=require('node:fs');
const mod=new WebAssembly.Module(fs.readFileSync(process.argv[2]));
if(WebAssembly.Module.imports(mod).length)throw Error('Unexpected imports');
const api=new WebAssembly.Instance(mod).exports;
const ptr=api.probe_log();
if(process.argv[3]==='short'){
    for(let n=1;n<=96;n++)for(let k=1;k<=n;k++){
        const len=api.short_transcript(n,k,8);
        fs.writeFileSync(1,Buffer.from(api.memory.buffer,ptr,len));
    }
}else if(process.argv[3]==='replay'){
    const input=fs.readFileSync(0), memory=new Uint8Array(api.memory.buffer);
    let p=0;
    for(let i=0;i<23;i++){
        const n=input.readUInt32LE(p);
        p+=4;
        if(![8192,32768,65536].includes(n)||p+n+n/16>input.length)throw Error('Invalid replay');
        memory.set(input.subarray(p,p+n/16),api.replay_message());
        p+=n/16;
        memory.set(input.subarray(p,p+n),api.replay_input());
        p+=n;
        const len=api.replay(n,8,i);
        fs.writeFileSync(1,Buffer.from(api.memory.buffer,ptr,len));
    }
    if(p!==input.length)throw Error('Trailing data');
}else for(let i=0;i<api.shape_count();i++){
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
    }else for(let mode=0;mode<9;mode++){
        console.error(i,mode);
        const len=api.transcript(i,8,mode);
        fs.writeFileSync(1,Buffer.from(api.memory.buffer,ptr,len));
    }
}
