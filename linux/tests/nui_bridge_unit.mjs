// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the same isolated-root JS that WebKit injects; this is not a browser/render test.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
const h = fs.readFileSync(new URL('../nui/nui_page.hpp',import.meta.url),'utf8');
const script = name => h.match(new RegExp('\\b'+name+' = R"NUIJS\\(([\\s\\S]*?)\\)NUIJS"'))[1];
const messages=[], frames=[], handlers=new Map(), timers=new Map();
const ctx={location:{href:'vnui://nui/'}, TextEncoder, webkit:{messageHandlers:{vimp:{postMessage:m=>messages.push(m)}}},
 addEventListener:(k,fn)=>handlers.set(k,fn),setTimeout(fn){const n=++ctx.seq;timers.set(n,fn);return n;},seq:0,
 clearTimeout:n=>timers.delete(n),document:{body:{appendChild(){},prepend(){}},createElement(){
 const frame={style:{},classList:{toggle(){}},contentWindow:{out:[],postMessage(msg,origin){this.out.push({msg,origin});}},setAttribute(){},remove(){}};
 frames.push(frame);return frame;}}};
ctx.window=ctx;ctx.top=ctx;
vm.runInNewContext(script('kRootJs'),ctx);
new vm.Script(script('kShimJs').replace('__RES__','"test"'));
assert.equal(messages.shift().t,'root_ready');
ctx.__vimpControl('page','inv','vnui://cfx-nui-inv/index.html','vnui://cfx-nui-inv');
const fr=frames[0],origin='vnui://cfx-nui-inv',gen='a'.repeat(32),other='b'.repeat(32), send = (body,g=gen,o=origin,source=fr.contentWindow)=>handlers.get('message')({data:{...body,gen:g},source,origin:o});
const out=fr.contentWindow.out;
const init={__vimpFrameInit:1}, ready={__vimpFrameReady:1};
const arg='quotes " and \\ with newline\n',call={__vimpCall:1,id:1,name:'save',res:'shop',body:JSON.stringify({text:arg})};
ctx.__vimpControl('message','inv',JSON.stringify({text:arg}));
send(init); assert.equal(out.length,0);
send(ready);assert.equal(out.length,1);assert.equal(out[0].msg.text,arg);assert.equal(out[0].origin,origin);
ctx.__vimpControl('message','inv','not JSON');assert.equal(out.length,1);
send(call,gen,'vnui://cfx-nui-other');send(call,gen,origin,{});assert.equal(messages.length,0);
send(call); const first=messages.shift();assert.equal(first.t,'call');assert.equal(first.owner,'inv');assert.equal(first.res,'shop');assert.equal(first.body,call.body);
send(init,other);send(ready,other);ctx.__vimpControl('reply',String(first.id),'stale');
assert.equal(out.length,1);assert.equal(timers.size,0);
send(call,other);const fresh=messages.shift();ctx.__vimpControl('reply',String(fresh.id),'ok');
assert.equal(out.at(-1).msg.text,'ok');assert.equal(out.at(-1).msg.gen,other);
send(call,other);messages.shift();const timer=[...timers.values()][0];timer();
assert.equal(timers.size,0);assert.equal(out.at(-1).msg.error,'timeout');
for(let id=1;id<=65;id++)send({...call,id},other);
assert.equal(messages.length,64);assert.equal(out.at(-1).msg.error,'limit');
send({__vimpCancel:1,id:1},other);assert.equal(timers.size,63);
ctx.__vimpControl('drop','inv');assert.equal(timers.size,0);
ctx.__vimpControl('personalPage','mine','vnui://personal/mine/index.html');
ctx.__vimpControl('personalMessage','mine',JSON.stringify({paused:true,label:arg}));frames[1].onload();
assert.equal(frames[1].contentWindow.out[0].msg.label,arg);
console.log('NUI bridge OK: queued data, malformed JSON, frame + origin + generation, target/owner, stale reply, deadlines, cap, cancel, drop, personal page.');
