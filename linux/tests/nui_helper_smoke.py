#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Smoke the actual WebKitGTK helper over its stdin/stdout protocol; no game or remote URL.
Usage: xvfb-run -a python3 linux/tests/nui_helper_smoke.py path/to/vimp-linux-nui
"""
import os
import selectors
import struct
import subprocess
import sys
import time

U32 = struct.Struct("<I")
def frame(kind, *fields):
    data = bytes([kind])
    for field in fields:
        if isinstance(field, str):
            field = field.encode()
        data += U32.pack(len(field)) + field
    return U32.pack(len(data)) + data

def run(binary):
    # The page reports a real fetch callback after receiving the public UI message
    # and applies its reply to the visible pixels; neither step uses an external service.
    html = """<!doctype html><body style="background:rgb(248,32,16)"><script>
    window.addEventListener('message', async event => {
      if(event.data?.smoke !== 'say "hello"')return;
      const response=await fetch('https://smoke/hello',{method:'POST',body:JSON.stringify({ok:true})});
      if((await response.json()).ack===7)document.body.style.background='rgb(16,248,32)';
    });
    </script>ready</body>"""
    with subprocess.Popen([binary,'--size','128x96'],stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE,bufsize=0) as proc:
        r = selectors.DefaultSelector()
        r.register(proc.stdout,selectors.EVENT_READ)
        raw = bytearray()
        seen = set()
        deadline = time.monotonic()+30
        try:
            while time.monotonic()<deadline:
                if not r.select(max(0,deadline-time.monotonic())): break
                data=os.read(proc.stdout.fileno(),65536)
                if not data: raise RuntimeError(f'helper ended ({proc.poll()}); observed {seen}')
                raw.extend(data)
                while len(raw)>=4:
                    n=U32.unpack_from(raw)[0]
                    if n>64*1024*1024 or n<1: raise ValueError('invalid frame length')
                    if len(raw)<n+4: break
                    packet=bytes(raw[4:n+4]);del raw[:n+4]
                    kind=packet[0]; at=1;fields=[]
                    while at<len(packet):
                        size=U32.unpack_from(packet,at)[0];at+=4
                        if at+size>len(packet):raise ValueError('short field')
                        fields.append(packet[at:at+size]);at+=size
                    if kind==11 and 'root' not in seen:
                        seen.add('root');proc.stdin.write(frame(1,'smoke','index.html',html)+
                            frame(2,'smoke','index.html')+frame(4,'smoke','{"smoke":"say \\"hello\\""}'))
                    elif kind==10 and fields[:3]==[b'smoke',b'hello',b'{"ok":true}']:
                        seen.add('callback');proc.stdin.write(frame(6,fields[3],'{"ack":7}'))
                    elif kind==17 and len(fields)==3:
                        x,y,w,h=struct.unpack('<IIII',fields[0])
                        assert struct.unpack('<III',fields[2])==(128,96,1)
                        assert 0<=x<x+w<=128 and 0<=y<y+h<=96 and len(fields[1])==w*h*4
                        if 'callback' in seen and bytes([16,248,32,255]) in fields[1]:
                            print('WebKitGTK smoke PASS: root, resource callback, reply and rendered green pixels')
                            return
            raise RuntimeError(f'timeout; observed {seen}')
        finally:
            proc.stdin.close()
            r.close()
            try:proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill();proc.wait()
if __name__=='__main__':run(sys.argv[1])
