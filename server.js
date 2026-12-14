const http=require('http'),fs=require('fs'),rooms=new Map()
http.createServer(async(req,res)=>{
function end(code,data=''){res.writeHead(code,{'Content-Type':code===200?'text/html; charset=utf-8':'application/json','Cache-Control':'no-store'});res.end(data)}
if(req.url==='/')return end(200,fs.readFileSync(__dirname+'/index.html'))
if(req.url==='/coach' && req.method==='POST'){
  let input='';
  try {
    for await (const part of req) {
      input += part;
      if (input.length > 1000) return end(413);
    }
    // Protocol: <board64> <side> <castling> <ep> <depth>
    if (!/^[pnbrqkPNBRQK.]{64} [wb] (?:-|\d{1,2}(?:,\d{1,2})*) (?:-|\d{1,2}) [1-6]$/.test(input)) return end(400);
    const {spawn} = require('node:child_process');
    const binary = __dirname + (process.platform === 'win32' ? '/coach.exe' : '/coach');
    const engine = spawn(binary, [], {timeout:2500, windowsHide:true});
    let output = '';
    engine.stdin.on('error', () => {});
    engine.on('error', () => end(503));
    engine.stdout.on('data', chunk => output += chunk);
    engine.on('close', code => {
      if (res.writableEnded) return;
      // Engine: <from> <to> <promo> <score> <replyFrom> <replyTo>
      const r = /^(-?\d+) (-?\d+) (\S) (-?\d+) (-?\d+) (-?\d+)\s*$/.exec(output);
      if (code !== 0 || !r) return end(400);
      end(201, JSON.stringify({
        from:Number(r[1]), to:Number(r[2]), promo:r[3],
        score:Number(r[4]), replyFrom:Number(r[5]), replyTo:Number(r[6])
      }));
    });
    engine.stdin.end(input);
  } catch { end(400); }
  return;
}
if(!/^\/room\/[a-f0-9-]{36}$/.test(req.url)||req.method!='POST')return end(404)
try{
let body=''
for await(let part of req){body+=part;if(body.length>1500)return end(413)}
let {key,state,version}=JSON.parse(body),r=rooms.get(req.url)
if(!/^[a-f0-9-]{36}$/.test(key))return end(400)
if(state&&(!Array.isArray(state)||state.length!==6||typeof state[0]!='string'||!/^[ pnbrqkmdPNBRQKMD]{64}$/.test(state[0])||!Array.isArray(state[4])))return end(400)
if(!r){if(!state||version!==-1)return end(404);r={first:key,v:0,state};rooms.set(req.url,r)}
let white=r.first===key
if(!white){r.second ||= key;if(key!==r.second)return end(403)}
if(state&&r.v===version&&white===r.state[1]){r.state=state;r.v++}
r.time=Date.now();end(201,JSON.stringify({white,v:r.v,state:r.state}))
}catch{end(400)}
}).listen(process.env.PORT||3000,function(){console.log('Atlas at http://localhost:'+this.address().port)})
setInterval(()=>{for(let [k,r] of rooms)if(Date.now()-r.time>86400000)rooms.delete(k)},600000)


