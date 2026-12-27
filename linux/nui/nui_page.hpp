// SPDX-License-Identifier: GPL-3.0-or-later
// The two scripts the page helper puts in front of every page: the root page that holds one iframe per resource page
// and the shim each resource page gets. They are the Windows helper's (cli/src/nui.rs, ROOT and SHIM) with the
// transport changed (the host reads `window.webkit.messageHandlers.vimp`, not `window.ipc`), the page addresses
// vnui://cfx-nui-<resource>/ in place of https://cfx-nui-<resource>/. Only the isolated root can call the helper.
#pragma once

namespace vimp_nui {

inline constexpr const char *kRootHtml = R"NUIJS(<!doctype html><html><head><meta charset="utf-8"><link rel="icon" href="data:,"><style>
html,body{margin:0;width:100%;height:100%;overflow:hidden;background:transparent}
iframe{position:fixed;inset:0;width:100%;height:100%;border:0;background:transparent;pointer-events:none;z-index:1}
iframe.focus{pointer-events:auto;z-index:1000000}
iframe.personal{z-index:0;pointer-events:none}iframe.personal.hide{visibility:hidden}
</style></head><body></body></html>)NUIJS";

inline constexpr const char *kRootJs = R"NUIJS((function () {
'use strict';
if (window !== window.top || location.href !== 'vnui://nui/') return;
const frames = new Map(), calls = new Map(), personal = new Map();
let next = 1, order = 0, focus = {res:'', kb:false, cursor:false};
const genOK = s => typeof s === 'string' && /^[a-f0-9]{32}$/.test(s);
const send = msg => window.webkit.messageHandlers.vimp.postMessage(msg);
const deliver = (fr, data) => fr.el.contentWindow.postMessage(data, fr.origin);
const focusFrame = fr => {
 const on = fr.res === focus.res && (focus.kb || focus.cursor);
 fr.el.classList.toggle('focus', on && focus.cursor);
 fr.el.style.zIndex = on ? '1000000' : String(fr.z);
 if (on && focus.kb && fr.gen) { fr.el.focus(); fr.el.contentWindow.focus(); }
};
function forget(id) {
 const call = calls.get(id);
 if (call) { clearTimeout(call.timer); calls.delete(id); call.owner.pending.delete(call.localId); }
 return call;
}
function reply(id, text, error) {
 const c = forget(id);
 if (!c || frames.get(c.owner.res) !== c.owner || c.owner.gen !== c.gen) return;
 deliver(c.owner,{__vimpReply:1,id:c.localId,gen:c.gen,text:text||'{}',error});
}
function drop(res) {
 const fr = frames.get(res); if (!fr) return;
 for (const id of fr.pending.values()) forget(id);
 frames.delete(res); fr.el.remove();
 if (focus.res === res) focus = {res:'',kb:false,cursor:false};
}
function page(res,url,origin) {
 drop(res);
 const el = document.createElement('iframe');
 el.setAttribute('allowtransparency','true');
 el.setAttribute('allow','clipboard-read; clipboard-write; autoplay');
 el.setAttribute('sandbox','allow-same-origin allow-scripts allow-forms allow-modals allow-downloads');
 const fr = {res,el,origin,gen:null,ready:false,q:[],qBytes:0,pending:new Map(),z:++order};
 frames.set(res,fr); el.style.zIndex=String(fr.z); el.src=url; document.body.appendChild(el);
}
function message(fr, json) {
 if (!fr) return;
 // Even JSON-looking messages are data; an invalid argument must not become JavaScript.
 let data; try { data=JSON.parse(json); } catch (_) { return; }
 if (fr.ready) return deliver(fr,data);
 if (json.length > 1048576) return;
 while(fr.q.length && (fr.q.length >= 256 || fr.qBytes + json.length > 1048576)) fr.qBytes -= fr.q.shift().size;
 fr.q.push({data,size:json.length}); fr.qBytes += json.length;
}
function personalDrop(name) { const fr=personal.get(name); if(fr){fr.el.remove();personal.delete(name);} }
function personalPage(name,url) {
 personalDrop(name);
 const el=document.createElement('iframe');el.className='personal';
 el.setAttribute('sandbox','allow-scripts');el.setAttribute('allowtransparency','true');el.setAttribute('tabindex','-1');
 el.setAttribute('referrerpolicy','no-referrer');const fr={el,ready:false,last:null};personal.set(name,fr);
 // Personal pages deliberately have opaque origins and receive only their own, read-only feed.
 el.onload=()=>{fr.ready=true;if(fr.last!==null)el.contentWindow.postMessage(fr.last,'*');};
 el.src=url;document.body.prepend(el);
}
window.__vimpControl = (op,a,b,c) => {
 switch(op) {
 case 'page': return page(a,b,c);
 case 'drop': return drop(a);
 case 'focus': focus={res:a,kb:b==='1',cursor:c==='1'}; for(const fr of frames.values())focusFrame(fr); break;
 case 'message': return message(frames.get(a),b);
 case 'reply': return reply(Number(a),b);
 case 'personalDrop': return personalDrop(a);
 case 'personalPage': return personalPage(a,b);
 case 'personalMessage': {
   const fr=personal.get(a); if(!fr)return;
   let data;try{data=JSON.parse(b);}catch(_){return;}
   fr.el.classList.toggle('hide',!!(data&&data.paused));
   if(fr.ready)fr.el.contentWindow.postMessage(data,'*');else fr.last=data;
 }
 }
};
window.addEventListener('message',e=>{
 const d=e.data;if(!d||typeof d!=='object'||!genOK(d.gen))return;
 let owner;
 for(const f of frames.values()){if(e.source===f.el.contentWindow && e.origin===f.origin){owner=f;break;}}
 if(!owner)return;
 if(d.__vimpFrameInit===1) {
   if(owner.gen!==d.gen){for(const id of owner.pending.values())forget(id);owner.gen=d.gen;owner.ready=false;}
   return;
 }
 if(d.__vimpFrameReady===1 && d.gen===owner.gen) {
   owner.ready=true;
   for(const item of owner.q)deliver(owner,item.data);
   owner.q=[];owner.qBytes=0;focusFrame(owner);return;
 }
 if(d.gen!==owner.gen)return;
 if(d.__vimpCancel===1){
   const id=owner.pending.get(d.id);if(id!==undefined)forget(id);return;
 }
 if(d.__vimpCall===1) {
   const localId=d.id;
   if(!Number.isSafeInteger(localId)||localId<1||owner.pending.has(localId))return;
   const name=d.name,res=d.res||owner.res,body=d.body;
   if(typeof name!=='string'||!name.length||name.length>512||typeof res!=='string'||!/^[A-Za-z0-9_.-]{1,128}$/.test(res)||
      typeof body!=='string'||body.length>1048576||new TextEncoder().encode(body).length>1048576||
      owner.pending.size>=64||calls.size>=512){
      deliver(owner,{__vimpReply:1,id:localId,gen:d.gen,error:'limit'});return;
   }
   while(calls.has(next))next=next===0x7fffffff?1:next+1;
   const id=next; next=next===0x7fffffff?1:next+1;
   owner.pending.set(localId,id);calls.set(id,{owner,gen:d.gen,localId,timer:setTimeout(()=>reply(id,'','timeout'),15000)});
   try{send({t:'call',id,owner:owner.res,res,name,body});}catch(_){reply(id,'','unavailable');}
 }else if(d.__vimpOpenUrl===1 && typeof d.url==='string' && d.url.length<=2048){send({t:'open_url',url:d.url});
 }else if(d.__vimpConsole===1 && typeof d.msg==='string'){send({t:'console',res:owner.res,lv:d.lv===2?2:d.lv===1?1:0,msg:d.msg.slice(0,512)});
 }else if(d.__vimpLog===1 && typeof d.msg==='string'){send({t:'log',res:owner.res,msg:d.msg.slice(0,512),stack:typeof d.stack==='string'?d.stack.slice(0,2048):''});}
});
send({t:'root_ready'});
})();
)NUIJS";

inline constexpr const char *kShimJs = R"NUIJS((function(){var R=__RES__,RL=R.toLowerCase(),P=window.parent,RO='vnui://nui',pend=new Map(),seq=1;
var gen=Array.from(crypto.getRandomValues(new Uint8Array(16)),function(b){return ('0'+b.toString(16)).slice(-2)}).join('');
function toRoot(m){m.gen=gen;P.postMessage(m,RO)}
// Register this document before its own scripts can fetch a callback. The root
// authenticates the exact frame+origin and keeps replies scoped to this generation.
toRoot({__vimpFrameInit:1});
function sigReady(){toRoot({__vimpFrameReady:1})}
if(document.readyState==='loading')document.addEventListener('DOMContentLoaded',sigReady,{once:true});else sigReady();
window.GetParentResourceName=function(){return R};
window.invokeNative=function(t,a){if(t==='openUrl'&&typeof a==='string')toRoot({__vimpOpenUrl:1,url:a})};
window.addEventListener('message',function(e){
 if(e.source===P&&e.origin===RO&&e.data&&e.data.__vimpReply===1){
  if(e.data.gen===gen){var v=pend.get(e.data.id);if(v){clearTimeout(v.timer);pend.delete(e.data.id);
   if(e.data.error)v.fail(new Error('NUI callback: '+e.data.error));else v.ok(e.data.text)}}
  e.stopImmediatePropagation();return}},true);
function post(res,name,body,signal){return new Promise(function(ok,fail){
 if(signal&&signal.aborted)return fail(new DOMException('Aborted','AbortError'));
 if(pend.size>=64)return fail(new Error('NUI callback limit'));
 var id=seq++;
 function cleanup(){clearTimeout(timer);pend.delete(id);if(signal)signal.removeEventListener('abort',abort)}
 function abort(){cleanup();try{toRoot({__vimpCancel:1,id:id})}catch(e){}fail(new DOMException('Aborted','AbortError'))}
 var timer=setTimeout(function(){cleanup();fail(new Error('NUI callback timed out'))},16000);
 pend.set(id,{ok:function(v){cleanup();ok(v)},fail:function(e){cleanup();fail(e)},timer:timer});
 if(signal)signal.addEventListener('abort',abort,{once:true});
 try{toRoot({__vimpCall:1,id:id,res:res,name:name,body:body==null?'{}':String(body)})}
 catch(e){cleanup();fail(e)}
})}
var logN=0,logT=Date.now();
function sendLog(m,stack){try{var now=Date.now();if(now-logT>2000){logT=now;logN=0}if(++logN>10)return;
 var o={__vimpLog:1,msg:String(m).slice(0,512)};if(stack!==undefined)o.stack=String(stack).slice(0,2048);toRoot(o)}catch(e){}}
window.addEventListener('error',function(e){sendLog((e.message||'error')+(e.filename?' @ '+e.filename+':'+e.lineno:''),e.error&&e.error.stack||'')});
window.addEventListener('unhandledrejection',function(e){var r=e.reason;sendLog('unhandled rejection: '+(r&&r.stack||r&&r.message||r),r&&r.stack||'')});
(function(){var cn=0,ct=Date.now();function say(lv,args){try{var now=Date.now();if(now-ct>2000){ct=now;cn=0}if(++cn>30)return;var a=[];
 for(var i=0;i<args.length;i++){var x=args[i];a.push(typeof x==='string'?x:(x&&x.message)||(function(){try{return JSON.stringify(x)}catch(e){return String(x)}})())}
 toRoot({__vimpConsole:1,lv:lv,msg:a.join(' ').slice(0,512)})}catch(e){}}
[['log',0],['info',0],['debug',0],['warn',1],['error',2]].forEach(function(p){var f=console[p[0]];console[p[0]]=function(){say(p[1],arguments);if(f)return f.apply(console,arguments)}})})();
var CE=console.error;if(CE)console.error=function(){try{var a=[];for(var i=0;i<arguments.length;i++)a.push(typeof arguments[i]==='string'?arguments[i]:(arguments[i]&&arguments[i].message)||String(arguments[i]));sendLog(a.join(' '))}catch(e){}return CE.apply(console,arguments)};
function rw(u){if(typeof u!=='string')return u;var m=u.match(/^nui:\/\/([A-Za-z0-9_-]+)\/(.*)$/i);
 return m?'vnui://cfx-nui-'+m[1].toLowerCase()+'/'+m[2]:u}
function rwCss(v){return typeof v==='string'&&/nui:\/\//i.test(v)?v.replace(/nui:\/\/([A-Za-z0-9_-]+)\//gi,function(_,h){return'vnui://cfx-nui-'+h.toLowerCase()+'/'}):v}
function cb(u,m){try{u=rw(String(u));var x=new URL(u,location.href);var h=x.hostname.toLowerCase(),p=x.protocol;
 if(p!=='https:'&&p!=='http:'&&p!=='vnui:')return null;
 var cfx=h.indexOf('cfx-nui-')===0;
 var meth=String(m||'GET').toUpperCase();
 if(cfx){if(meth==='GET'||meth==='HEAD'||meth==='OPTIONS')return null;h=h.slice(8)}
 else if(h.indexOf('.')>=0||h==='localhost')return null;
 var name=decodeURIComponent(x.pathname.replace(/^\//,''));if(!name)return null;
 return[h===RL?R:h,name]}catch(e){}return null}
function readBody(b){if(b==null)return Promise.resolve('{}');
 if(typeof b==='string')return Promise.resolve(b);
 if(typeof URLSearchParams!=='undefined'&&b instanceof URLSearchParams)return Promise.resolve(b.toString());
 if(typeof FormData!=='undefined'&&b instanceof FormData){var o={};b.forEach(function(v,k){o[k]=v});return Promise.resolve(JSON.stringify(o))}
 if(typeof Blob!=='undefined'&&b instanceof Blob)return b.text();
 if(typeof ArrayBuffer!=='undefined'&&(b instanceof ArrayBuffer||ArrayBuffer.isView(b))){try{return Promise.resolve(new TextDecoder().decode(b))}catch(e){}}
 return Promise.resolve(String(b))}
function resp(t){if(t==null||t==='')t='{}';return new Response(t,{status:200,headers:{'Content-Type':'application/json; charset=UTF-8'}})}
var F=window.fetch;window.fetch=function(u,o){
 var isReq=u&&typeof u==='object'&&typeof u.url==='string';
 var url=rw(isReq?u.url:typeof u==='string'?u:String(u));
 var meth=(o&&o.method)||(isReq&&u.method)||'GET';
 var c=cb(url,meth);
 if(!c){if(isReq){if(url!==u.url)return F.call(this,new Request(url,u),o);return F.apply(this,arguments)}
  return F.call(this,url,o)}
 var sig=(o&&o.signal)||(isReq&&u.signal);
 if(sig&&sig.aborted)return Promise.reject(new DOMException('The operation was aborted.','AbortError'));
 var bp=(o&&o.body!=null)?readBody(o.body):(isReq&&meth.toUpperCase()!=='GET'&&meth.toUpperCase()!=='HEAD'?u.clone().text().then(function(t){return t||'{}'}):Promise.resolve('{}'));
 return bp.then(function(b){return post(c[0],c[1],b,sig)}).then(resp)};
var X=window.XMLHttpRequest.prototype,O=X.open,S=X.send,H=X.setRequestHeader;
X.open=function(m,u){this.__vm=m||'GET';var ru=rw(typeof u==='string'?u:String(u));this.__vu=ru;this.__v=cb(ru,this.__vm);
 if(!this.__v){var a=Array.prototype.slice.call(arguments);a[1]=ru;return O.apply(this,a)}};
X.setRequestHeader=function(){if(!this.__v)return H.apply(this,arguments)};
X.send=function(b){var t=this;if(!t.__v)return S.apply(t,arguments);
 readBody(b).then(function(body){return post(t.__v[0],t.__v[1],body)}).then(function(r){
  var rt=t.responseType||'',rv=r;
  if(rt==='json'){try{rv=JSON.parse(r)}catch(e){rv=null}}
  else if(rt==='arraybuffer'){try{rv=new TextEncoder().encode(r).buffer}catch(e){}}
  else if(rt==='blob'){rv=new Blob([r],{type:'application/json; charset=UTF-8'})}
  Object.defineProperty(t,'readyState',{value:4,configurable:true});
  Object.defineProperty(t,'status',{value:200,configurable:true});
  Object.defineProperty(t,'statusText',{value:'OK',configurable:true});
  Object.defineProperty(t,'response',{value:rv,configurable:true});
  Object.defineProperty(t,'responseURL',{value:t.__vu||'',configurable:true});
  if(rt===''||rt==='text')Object.defineProperty(t,'responseText',{value:r,configurable:true});
  t.getResponseHeader=function(k){return String(k).toLowerCase()==='content-type'?'application/json; charset=UTF-8':null};
  t.getAllResponseHeaders=function(){return'content-type: application/json; charset=UTF-8\r\n'};
  ['readystatechange','load','loadend'].forEach(function(ev){t.dispatchEvent(new Event(ev))})},function(){
  Object.defineProperty(t,'readyState',{value:4,configurable:true});Object.defineProperty(t,'status',{value:0,configurable:true});
  ['readystatechange','error','loadend'].forEach(function(ev){t.dispatchEvent(new Event(ev))})})};
function wrapProp(C,k,fn){try{var d=Object.getOwnPropertyDescriptor(C.prototype,k);if(!d||!d.set)return;
 Object.defineProperty(C.prototype,k,{configurable:true,enumerable:d.enumerable,get:d.get,set:function(v){d.set.call(this,fn(v))}})}catch(e){}}
[window.HTMLImageElement,window.HTMLMediaElement,window.HTMLScriptElement,window.HTMLSourceElement,window.HTMLIFrameElement].forEach(function(c){if(c)wrapProp(c,'src',rw)});
if(window.HTMLLinkElement)wrapProp(window.HTMLLinkElement,'href',rw);
if(window.Audio){var OA=window.Audio;window.Audio=function(u){return u===undefined?new OA():new OA(rw(u))};window.Audio.prototype=OA.prototype}
var SA=Element.prototype.setAttribute;Element.prototype.setAttribute=function(k,v){
 var kl=String(k).toLowerCase();
 if(kl==='src'||kl==='href'||kl==='poster')v=rw(v);else if(kl==='style')v=rwCss(v);
 return SA.call(this,k,v)};
if(window.CSSStyleDeclaration){
 if(CSSStyleDeclaration.prototype.setProperty){var SP=CSSStyleDeclaration.prototype.setProperty;
  CSSStyleDeclaration.prototype.setProperty=function(p,v,pr){return SP.call(this,p,rwCss(v),pr)}}
 wrapProp(CSSStyleDeclaration,'backgroundImage',rwCss);
 wrapProp(CSSStyleDeclaration,'background',rwCss);
}
})();)NUIJS";

}  // namespace vimp_nui
