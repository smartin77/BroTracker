"""Production current-BTT download verifier; explicit developer action, host RAM.
Usage: production_download.py NEW_LOG_DIR BOARD EXPECTED_BUILD VALIDATOR_EXE
Optional fifth argument: verified private fixture path (no browsing or staging).
Busy is a correlated rejection; only an explicit bounded fresh-ID retry is made
before ACCEPT. Accepted operations are never reopened/replayed on uncertainty.
"""
import json,struct,zlib,time,secrets,sys,subprocess,os,tempfile
from pathlib import Path
from production_link import Verifier,encode

def descriptor(total=0,revision=0,btt_crc=0,path=b'current'):
 return struct.pack('<HHQIIIIIIHH',1,0,revision,total,0,btt_crc,0,0,0,len(path),0)+path

def checked_busy(row,total):
 assert row['kind']==13 and row['value']==9
 assert len(row['body'])==32 and struct.unpack('<IIIIIHHQ',row['body'])==(0,0,total,0,0,1,0,0),'Invalid Busy metadata; do not retry'

def validate_promote(data,reference,validator,destination):
 # Prior result survives every length/CRC/semantic/validator/write failure.
 assert data==reference,'Binary differs from legacy export/reference'
 assert len(data)>=32 and data[:4]==b'BTT1' and struct.unpack_from('<I',data,16)[0]==len(data)
 assert zlib.crc32(data[:20]+data[24:])==struct.unpack_from('<I',data,20)[0]
 fd,name=tempfile.mkstemp(prefix='btt-candidate-',suffix='.btt',dir=destination.parent)
 try:
  with os.fdopen(fd,'wb') as f:assert f.write(data)==len(data)
  r=subprocess.run([str(validator),name],capture_output=True,timeout=30)
  assert r.returncode==0,'Complete native BTT validator failed: '+repr(r.stdout+r.stderr)
  os.replace(name,destination) # Developer host result only, never session/Save durability.
  return r.stdout.decode()
 finally:
  if os.path.exists(name):os.unlink(name)

class DownloadVerifier(Verifier):
 def __init__(self,out,board,build,validator,fixture=None):
  super().__init__(out,board,build);self.validator=validator;self.fixture=fixture;self.measurements=[];self.busy=0
 def request(self,kind,operation=bytes(16),body=b'',flags=0,offset=0,value=0):
  self.write(encode(kind,self.link,body,operation,flags,offset,value))
 def legacy_export(self,identifier):
  nonce=secrets.token_hex(16);at=len(self.lines);self.send_text(f'BTBTT1 EXPORT 1 {identifier} {nonce}\n')
  self.wait(lambda:any(x.startswith(('BTBTT1 EXPORTBEGIN','BTBTT1 EXPORTERROR')) for x in self.lines[at:]),30)
  begin=next(x for x in self.lines[at:] if x.startswith('BTBTT1 EXPORTBEGIN')).split()
  generation,total,crc=map(int,begin[4:7]);assert begin[7]==self.boot and begin[8]==nonce
  data=bytearray()
  while len(data)<total:
   at=len(self.lines);self.send_text(f'BTBTT1 EXPORTNEXT 1 {identifier} {generation} {len(data)} {nonce}\n')
   self.wait(lambda:any(x.startswith(('BTBTT1 EXPORTDATA','BTBTT1 EXPORTERROR')) for x in self.lines[at:]))
   row=next(x for x in self.lines[at:] if x.startswith('BTBTT1 EXPORTDATA')).split();chunk=bytes.fromhex(row[8])
   assert list(map(int,row[3:7]))==[identifier,generation,len(data),len(chunk)] and zlib.crc32(chunk)==int(row[7]) and row[9]==nonce
   data.extend(chunk)
  at=len(self.lines);self.send_text(f'BTBTT1 EXPORTEND 1 {identifier} {generation} {len(data)} {nonce}\n')
  self.wait(lambda:any(x.startswith('BTBTT1 EXPORTDONE') for x in self.lines[at:]))
  assert len(data)==total and zlib.crc32(data[:20]+data[24:])==crc
  return bytes(data),generation,crc
 def open_current(self,flags=0,path=b'current'):
  deadline=time.monotonic()+8
  while True:
   operation=secrets.token_bytes(16);at=len(self.records);self.request(4,operation,descriptor(total=32 if flags else 0,path=path),flags)
   self.wait(lambda:any(x['operation']==operation.hex() and x['kind'] in [5,13,16] for x in self.records[at:]))
   response=next(x for x in self.records[at:] if x['operation']==operation.hex() and x['kind'] in [5,13,16])
   assert response['flags']==flags
   if response['kind']==13 and response['value']==9:
    checked_busy(response,32 if flags else 0)
    self.busy+=1;assert time.monotonic()<deadline,'Busy never settled';self.read(.04);continue
   return operation,response
 def download(self,reference,generation,embedded):
  operation,r=self.open_current();assert r['kind']==5
  d=struct.unpack('<HHQIIIIIIHH',r['body'][:40]);assert r['body'][40:]==b'current' and d==(1,0,generation,len(reference),0,embedded,0,0,0,7,0)
  assert r['value']==0
  # Deliberately stall initial credit. No DATA may arrive.
  at=len(self.records);self.read(.15);assert not any(x['kind']==6 and x['operation']==operation.hex() for x in self.records[at:])
  # Prove competing upload rejection is Busy without changing the active lease.
  competing=secrets.token_bytes(16);at=len(self.records);self.request(4,competing,descriptor(total=32),1)
  self.wait(lambda:any(x['operation']==competing.hex() and x['kind']==13 for x in self.records[at:]))
  busy=next(x for x in self.records[at:] if x['operation']==competing.hex());assert busy['flags']==1;checked_busy(busy,32)
  at=len(self.lines);self.send_text('BTTEST1 START\n');self.wait(lambda:'BTBTT1 ERROR retained-tune-or-load-busy' in self.lines[at:])
  self.request(18);self.wait(lambda:'BTTEST1 STOPPED' in self.lines[at:]);self.send_text('\n')
  data=bytearray();cursor=len(self.records);start=time.monotonic()
  self.request(7,operation,struct.pack('<I',0),offset=0,value=min(len(reference),2048))
  ended=None
  while ended is None:
   self.read(.01)
   while cursor<len(self.records):
    row=self.records[cursor];cursor+=1
    if row['operation']!=operation.hex():continue
    assert row['flags']==0
    if row['kind']==6:
     assert row['value']==0
     assert row['offset']==len(data) and len(row['body'])==min(512,len(reference)-len(data))
     data.extend(row['body'])
     if len(data)%1024==0 or len(data)==len(reference):self.request(7,operation,struct.pack('<I',len(data)),offset=len(data),value=min(len(reference),len(data)+2048))
    elif row['kind']==8:
     assert row['offset']==0 and row['value']==0;ended=row
    elif row['kind']==16:raise AssertionError('Download ERROR '+repr(row))
   assert time.monotonic()-start<20,'Transfer stalled; do not replay'
  total,raw=struct.unpack('<II',ended['body']);assert total==len(data)==len(reference) and raw==zlib.crc32(data)
  assert data==reference and zlib.crc32(data[:20]+data[24:])==embedded
  # Validate candidate before VERIFIED; prior host result is preserved on failure.
  native=validate_promote(bytes(data),reference,self.validator,self.out/'validated.btt')
  self.request(9,operation,struct.pack('<II',total,raw));self.read(.1)
  self.measurements.append(dict(bytes=total,elapsed_seconds=time.monotonic()-start,raw_crc=raw,generation=generation,btt_crc=embedded,native_validation=native,busy_rejections=self.busy))
 def run(self):
  self.open();self.legacy();assert 'BTBULK1 DOWNLOADCAP 1 1 current' in self.lines
  # Explicit STOP on already IDLE firmware initializes its ordinary audio owner.
  self.query('BTTEST1 STOP','BTTEST1 STOPPED')
  if self.fixture:
   assert self.fixture=='BTT-export-19ab5c0b68/ordinary.btt','Only verified private fixture permitted'
   rows=self.query('BTBTT1 LOAD 503 '+self.fixture,'BTBTT1 STATE 1 11 ')
   assert any('BTBTT1 STATE 1 11 ok ' in x for x in rows)
  reference,generation,embedded=self.legacy_export(1);(self.out/'legacy-reference.btt').write_bytes(reference)
  if self.fixture:
   expected=Path('build/btt-export/hardware-input/input.btt').read_bytes();assert reference==expected
  self.enter();self.download(reference,generation,embedded)
  for flags,path in [(1,b'current'),(0,b'Tunes/no-path-read.btt')]:
   _,row=self.open_current(flags,path);assert row['kind']==16 and row['value']==7
  operation,row=self.open_current();assert row['kind']==5
  self.request(14,operation);self.wait(lambda:any(x['kind']==15 and x['operation']==operation.hex() for x in self.records));self.send_text('\n')
  # Disconnect a separately admitted zero-credit operation; no replay after reconnect.
  operation,row=self.open_current();assert row['kind']==5
  boot=self.boot;self.close();time.sleep(.4);self.open();self.legacy(boot);self.enter()
  self.query('BTSTREAM1 GET','BTSTREAM1 BULKDOWNLOAD ');self.query('BTTEST1 STATUS','BTTEST1 STATE IDLE')
  self.query('BTBTT1 STATUS','BTBTT1 STATE 1 ')
  # Same complete source/generation after success, cancellation and disconnect.
  self.download(reference,generation,embedded)
  self.query('BTSTREAM1 GET','BTSTREAM1 BULKDOWNLOAD ');self.query('BTTEST1 STATUS','BTTEST1 STATE IDLE');self.close()
 def save(self,passed,error=None):
  super().save(passed,error);self.out.joinpath('measurements.json').write_text(json.dumps(self.measurements,indent=2))

def main():
 v=DownloadVerifier(Path(sys.argv[1]),sys.argv[2],sys.argv[3],Path(sys.argv[4]).resolve(),sys.argv[5] if len(sys.argv)>5 else None)
 try:v.run()
 except Exception as e:v.save(False,repr(e));raise
 else:v.save(True);print('Production BTT download integrity/lease/control/reconnect passed; normal IDLE, serial closed')
if __name__=='__main__':main()
