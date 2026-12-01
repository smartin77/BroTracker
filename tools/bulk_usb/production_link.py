"""Explicit production-only Windows CDC verifier; generated-data client unchanged.
Run with pyserial Python: production_link.py NEW_DIR BOARD EXPECTED_BUILD
No upload, SD mutation, editor changes or START/CONTINUE. Raw bytes retained.
"""
import json,struct,zlib,time,secrets,sys
from pathlib import Path
import serial
from serial.tools import list_ports
HEADER=struct.Struct('<BBH16s16sIIHH')
def encode(kind,link,body=b'',operation=bytes(16),flags=0,offset=0,value=0):
 raw=HEADER.pack(1,kind,flags,link,operation,offset,value,len(body),0)+body
 raw+=struct.pack('<I',zlib.crc32(raw));out=bytearray([0]);index=0;code=1
 for b in raw:
  if b==0:out[index]=code;index=len(out);out.append(0);code=1
  else:
   out.append(b);code+=1
   if code==255:out[index]=code;index=len(out);out.append(0);code=1
 out[index]=code;out.append(0);return bytes(out)
def decode(data):
 out=bytearray();at=0
 while at<len(data):
  code=data[at];assert code;at+=1;assert at+code-1<=len(data);out+=data[at:at+code-1];at+=code-1
  if code!=255 and at<len(data):out.append(0)
 assert len(out)>=52 and zlib.crc32(out[:-4])==struct.unpack('<I',out[-4:])[0]
 h=HEADER.unpack(out[:48]);assert h[0]==1 and h[7]<=512 and h[8]==0 and len(out)==52+h[7]
 return dict(kind=h[1],flags=h[2],link=h[3].hex(),operation=h[4].hex(),offset=h[5],value=h[6],body=bytes(out[48:-4]))
class Verifier:
 def __init__(self,out,board,build):
  self.out=out;out.mkdir(exist_ok=False);self.board=board;self.build=build;self.events=[];self.records=[];self.pending=bytearray();self.text=bytearray();self.lines=[];self.link=None;self.boot=None;self.closed=0;self.wire=None;self.history=[]
 def open(self):
  candidates=[x for x in list_ports.comports() if x.vid==0x16c0]
  assert len(candidates)==1 and candidates[0].pid==0x048a and candidates[0].serial_number==self.board
  self.wire=serial.Serial(candidates[0].device,115200,timeout=.01,write_timeout=2);self.pending.clear();self.text.clear();self.lines=[];self.link=None
 def close(self):
  if self.wire:self.wire.close();self.wire=None;self.closed+=1;self.history.extend(self.lines);self.lines=[]
 def write(self,b):
  self.events.append(dict(t=time.monotonic(),direction='TX',hex=b.hex()));at=0
  while at<len(b):
   n=self.wire.write(b[at:]);assert n>0;at+=n
 def read(self,seconds=.15):
  end=time.monotonic()+seconds
  while time.monotonic()<end:
   b=self.wire.read(min(self.wire.in_waiting or 1,4096))
   if not b:continue
   self.events.append(dict(t=time.monotonic(),direction='RX',hex=b.hex()));self.pending.extend(b)
   if self.link is None:
    while b'\n' in self.pending:
     s,_,rest=self.pending.partition(b'\n');self.pending[:]=rest;self.lines.append(s.decode('ascii').rstrip('\r'))
   else:
    while 0 in self.pending:
     packet,_,rest=self.pending.partition(b'\x00');self.pending[:]=rest
     if not packet:continue
     assert len(packet)<=568
     record=decode(packet);assert record['link']==self.link.hex();self.records.append(record)
     if record['kind']==3:
      self.text.extend(record['body'])
      while b'\n' in self.text:
       s,_,rest=self.text.partition(b'\n');self.text[:]=rest;self.lines.append(s.decode('ascii').rstrip('\r'))
    assert len(self.pending)<=568,'Raw output or oversized frame in framed mode'
 def wait(self,predicate,seconds=4):
  end=time.monotonic()+seconds
  while not predicate():assert time.monotonic()<end,'Protocol timeout';self.read(.03)
 def send_text(self,text):
  data=text.encode() if isinstance(text,str) else text
  if self.link is None:self.write(data)
  else:
   for at in range(0,len(data),512):self.write(encode(3,self.link,data[at:at+512]))
 def legacy(self,expected_boot=None):
  self.send_text('BTTEST1 HELLO\n');self.wait(lambda:any(x.startswith('BTPUBLISH1 NEXT ') for x in self.lines));self.read(.2)
  assert self.build in self.lines,'Wrong production build'
  assert 'BTTEST1 STATE IDLE' in self.lines
  # Initial HELLO may race bounded foreground entropy readiness. Read-only
  # discovery retries never generate entropy or enter binary mode implicitly.
  deadline=time.monotonic()+7
  while 'BTBULK1 CAP 1 512 4' not in self.lines:
   assert time.monotonic()<deadline,'Production boot identity/capability unavailable'
   self.send_text('BTTEST1 HELLO\n');self.read(.3)
  assert not any('GENERATED-NO-SD' in x for x in self.lines),'Diagnostic firmware refused'
  facts=[x for x in self.lines if x.startswith('BTDEVICE1 FACTS 1 '+self.board+' ')];assert facts
  boot=facts[-1].split()[4];assert len(boot)==32 and int(boot,16)!=0
  if expected_boot:assert boot==expected_boot,'Unexpected restart'
  self.boot=boot
 def enter(self):
  for attempt in range(4):
   nonce=secrets.token_bytes(16);at=len(self.lines);self.write(b'BTBULK1 ENTER 1 '+nonce.hex().encode()+b'\n')
   self.wait(lambda:any(x.startswith(('BTBULK1 READY','BTBULK1 ERROR')) for x in self.lines[at:]))
   replies=self.lines[at:];ready='BTBULK1 READY 1 '+nonce.hex()+' '+self.boot+' 512 4'
   if ready in replies:break
   assert 'BTBULK1 ERROR 1 busy' in replies;self.read(.2)
  else:raise AssertionError('Could not enter stopped/settled link')
  assert not self.pending,'Legacy tail after READY'
  self.link=nonce;at=len(self.records);self.write(b'\x00'+encode(1,nonce));self.wait(lambda:any(x['kind']==2 for x in self.records[at:]));self.read(.1)
 def query(self,command,prefix):
  at=len(self.lines);self.send_text(command+'\n');self.wait(lambda:any(x.startswith(prefix) for x in self.lines[at:]));return self.lines[at:]
 def run(self):
  self.open();self.legacy();self.enter()
  self.query('BTDEVICE1 GET 1','BTDEVICE1 FACTS 1 '+self.board+' '+self.boot)
  self.query('BTSTREAM1 GET','BTSTREAM1 VOICE 8 ')
  self.send_text('BTTEST1 STA');self.write(encode(18,self.link));self.wait(lambda:'BTTEST1 STOPPED' in self.lines)
  self.send_text('RT\n');self.send_text('\n');self.query('BTTEST1 STATUS','BTTEST1 STATE IDLE')
  assert 'BTTEST1 STARTED' not in self.lines
  self.send_text(b'X'*700+b'\n');self.query('BTDEVICE1 GET 1','BTDEVICE1 FACTS 1 '+self.board+' '+self.boot)
  path=b'Tunes/link-must-not-create.btt'
  for flags in [0,1]:
   operation=secrets.token_bytes(16);body=struct.pack('<HHQIIIIIIHH',1,0,1,4096 if flags else 0,0,0,0,0,0,len(path),0)+path
   at=len(self.records);self.write(encode(4,self.link,body,operation,flags))
   self.wait(lambda:any(x['kind']==16 and x['operation']==operation.hex() for x in self.records[at:]))
   r=next(x for x in self.records[at:] if x['kind']==16 and x['operation']==operation.hex());assert r['value']==7 and r['flags']==flags
   assert not any(x['kind'] in [5,9,11] for x in self.records[at:])
  old_boot=self.boot;old_link=self.link;self.close();time.sleep(.4);self.open();self.legacy(old_boot);self.enter();assert self.link!=old_link
  self.query('BTDEVICE1 GET 1','BTDEVICE1 FACTS 1 '+self.board+' '+self.boot)
  self.query('BTTEST1 STATUS','BTTEST1 STATE IDLE');self.close()
 def save(self,passed,error=None):
  self.close();self.out.joinpath('events.json').write_text(json.dumps(self.events,indent=2));self.out.joinpath('lines.log').write_text('\n'.join(self.history+self.lines)+'\n')
  self.out.joinpath('frames.json').write_text(json.dumps([{**r,'body_hex':r['body'].hex(),'body':None} for r in self.records],indent=2))
  for direction in ['TX','RX']:self.out.joinpath(direction+'.raw').write_bytes(b''.join(bytes.fromhex(x['hex']) for x in self.events if x['direction']==direction))
  self.out.joinpath('result.json').write_text(json.dumps(dict(passed=passed,error=error,board=self.board,boot=self.boot,closed_handles=self.closed),indent=2))
def main():
 v=Verifier(Path(sys.argv[1]),sys.argv[2],sys.argv[3])
 try:v.run()
 except Exception as e:v.save(False,repr(e));raise
 else:v.save(True);print('Production legacy/framed/control/unsupported/reconnect checks passed; serial closed')
if __name__=='__main__':main()
