"""Dedicated-card edit/checkpoint/reboot workflow. No uncertain mutation retries.
Reuses the established exclusive staging, card identity, archive and uploader.
Each physical action writes to a fresh evidence directory; no SD benchmark.
"""
import importlib.util,sys,json,hashlib,subprocess,re
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/btt-pattern-edit-persistence'
spec=importlib.util.spec_from_file_location('export_workflow',ROOT/'tools/teensy_diagnostics/btt_export/run.py')
w=importlib.util.module_from_spec(spec);spec.loader.exec_module(w);w.OUT=OUT
manifest=OUT/'physical-manifest.json'
if manifest.exists():w.MANIFEST=json.loads(manifest.read_text())
need=w.need

def identity(wire,result):
    rows=wire.ask('BTTEST1 HELLO',lambda r:any(s.startswith('BTPUBLISH1 NEXT 1 ') for s in r))
    need('BTTEST1 STATE IDLE' in rows,'Must be IDLE; no automatic STOP')
    facts=next(s.split() for s in rows if s.startswith('BTDEVICE1 FACTS 1 '))
    need(facts[3]==w.MANIFEST['expected_usb_serial'],'Board mismatch')
    stamp=re.search(rb'BTINS1 TUNINGBUILD 1 [^\x00\r\n]+',(ROOT/'.pio/build/teensy41_dev/firmware.elf').read_bytes()).group().decode()
    need(stamp in rows,'Running normal image differs from current build')
    route=facts[6] if facts[5]=='initialized' else 'bridge'
    wire.expect('BTAUDIO1 SET 1 '+route,'BTAUDIO1 SELECTED 1 '+route)
    wire.expect('BTBTT1 MEDIA 1',f"BTBTT1 MEDIA 1 {w.MANIFEST['expected_cid']} {w.MANIFEST['expected_sectors']} 32 64")
    result.update(board=facts[3],boot=facts[4],firmware=stamp,card=w.MANIFEST['expected_cid'])
    return rows,facts

def prepare():
    w.prepare()
    source=Path(__file__).with_name('fixture.cpp');folder=OUT/'hardware-input'
    command=['g++','-std=c++17','-O2','-I.',str(source),'tools/btt/foundation.cpp','-o',str(folder/'edited-fixture.exe')]
    with (OUT/'edited-fixture-build.log').open('xb') as log:need(subprocess.run(command,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT).returncode==0,'Fixture build')
    need(subprocess.run([str(folder/'edited-fixture.exe'),str(folder)],cwd=ROOT).returncode==0,'Fixture generation')
    data=(folder/'input.btt').read_bytes();(folder/'expected.btt').write_bytes(data)
    m=json.loads(manifest.read_text());m.update(bytes=len(data),input_sha256=hashlib.sha256(data).hexdigest(),edited_sha256=hashlib.sha256((folder/'edited.btt').read_bytes()).hexdigest());manifest.write_text(json.dumps(m,indent=2))
    header='#pragma once\n#include <cstdint>\n'+f'constexpr char kDirectory[]="/{m["directory"]}";\nconstexpr char kPath[]="/{m["path"]}";\nconstexpr char kStageCommand[]="STAGE {m["nonce"]}";\n'
    header+='constexpr uint8_t kFixture[]={'+','.join(map(str,data))+'};\n';(folder/'fixture_bytes.h').write_text(header)
    (OUT/'helper-source/main.cpp').write_text((ROOT/'tools/teensy_diagnostics/sd_session/physical.cpp').read_text())

def action(name):
    folder=OUT/('physical-'+name);folder.mkdir(exist_ok=False);wire=None;result=dict(action=name,passed=False)
    try:
        wire=w.Wire(folder)
        if name=='stage':
            rows=wire.expect('INFO','IDENTIFIED');need(f"MEDIA {w.MANIFEST['expected_cid']} {w.MANIFEST['expected_sectors']} 32" in rows,'Wrong card')
            result['legacy']=[s for s in rows if s.startswith('LEGACY ')];result['backings']=[list(map(int,s.split()[1:])) for s in rows if s.startswith('BACKING ')]
            need(all(' absent' in s for s in result['legacy'] if s.split()[1]!='/BroTracker/current.btsession'),'Recovery/draft state blocks replacement')
            rows=wire.expect('STAGE '+w.MANIFEST['nonce'],'STAGED',45)
            archive=next(s for s in rows if s.startswith('ARCHIVE '));need(archive=='ARCHIVE absent' or archive.endswith(' verified'),'Prior session archive uncertain');result['archive']=archive
            rows=wire.expect('DUMP','DUMPED',30);data=bytearray()
            for line in rows:
                if line.startswith('DATA '):
                    _,offset,encoded=line.split();need(int(offset)==len(data),'Dump offset');data.extend(bytes.fromhex(encoded))
            need(data==(OUT/'hardware-input/input.btt').read_bytes(),'Staged fixture mismatch');(folder/'readback.btt').write_bytes(data)
        elif name=='verify-saved-file':
            rows=wire.expect('INFO','IDENTIFIED');need(f"MEDIA {w.MANIFEST['expected_cid']} {w.MANIFEST['expected_sectors']} 32" in rows,'Wrong card')
            rows=wire.expect('DUMP','DUMPED',30);need('RECOVERY 0 0' in rows,'Explicit Save recovery siblings');data=bytearray()
            for line in rows:
                if line.startswith('DATA '):
                    _,offset,encoded=line.split();need(int(offset)==len(data),'Dump offset');data.extend(bytes.fromhex(encoded))
            need(data==(OUT/'hardware-input/edited.btt').read_bytes(),'Saved original destination mismatch');(folder/'saved-original.btt').write_bytes(data)
            result.update(bytes=len(data),sha256=hashlib.sha256(data).hexdigest())
        else:
            hello,facts=identity(wire,result)
            if name in ('edit','edit-confirmed-idle'):
                need(json.loads((OUT/'physical-stage/result.json').read_text())['passed'],'No protected staging')
                wire.close();wire=None
                args=[str(OUT/'client.exe'),str(folder/'shared-btx'),w.MANIFEST['expected_usb_serial'],facts[4]]
                (folder/'command.json').write_text(json.dumps(args,indent=2));need(subprocess.run(args,cwd=ROOT,timeout=200).returncode==0,'Shared BTX edit client failed; no retry')
                data=(folder/'shared-btx/exported.btt').read_bytes();need(data==(OUT/'hardware-input/edited.btt').read_bytes(),'Edited full export mismatch')
                result.update(bytes=len(data),sha256=hashlib.sha256(data).hexdigest())
                again=folder/'after-client';again.mkdir();wire=w.Wire(again);identity(wire,result)
            elif name=='checkpoint':
                need(json.loads((OUT/'physical-edit-confirmed-idle/result.json').read_text())['passed'],'No verified edits')
                wire.expect('BTSTORE1 READY 1','BTSTORE1 READY 1');wire.expect('BTSTORE1 SAVE 2 1 1 1 0','BTSTORE1 RESULT 1 save ok 0',45)
                rows=wire.ask('BTTEST1 HELLO',lambda r:any(s.startswith('BTPUBLISH1 NEXT 1 ') for s in r));lineage=next(s for s in rows if s.startswith('BTSESSION1 LINEAGE 1 '));need(lineage.split()[3]=='1','Not durable');result['lineage']=lineage
            elif name=='reboot-export':
                checkpoint=json.loads((OUT/'physical-checkpoint/result.json').read_text());need(checkpoint['passed'],'No checkpoint')
                need('BTSTORE1 RESULT 1 session-boot ok 0' in hello and checkpoint['lineage'] in hello,'Session boot/lineage mismatch')
                wire.close();wire=None;target=folder/'windows-btx'
                args=[str(ROOT/'deploy/windows/BroTrackerTerminal.exe'),'--export-btt',str(target),w.MANIFEST['expected_usb_serial'],facts[4]]
                (folder/'command.json').write_text(json.dumps(args,indent=2));need(subprocess.run(args,cwd=ROOT,timeout=200).returncode==0,'Delivered BTX export failed')
                data=(target/'exported.btt').read_bytes();need(data==(OUT/'hardware-input/edited.btt').read_bytes(),'Fresh boot edited bytes mismatch')
                result.update(bytes=len(data),sha256=hashlib.sha256(data).hexdigest());again=folder/'after-client';again.mkdir();wire=w.Wire(again);identity(wire,result)
            elif name=='postboot-save':
                need(json.loads((OUT/'physical-reboot-export/result.json').read_text())['passed'],'No boot verification')
                rows=wire.ask('BTBTT1 SAVE 1 1',lambda r:any(s.startswith('BTBTT1 SAVED 1 1 ') for s in r),45)
                saved=next(s.split() for s in rows if s.startswith('BTBTT1 SAVED 1 1 '));need(saved[4]=='saved' and saved[8:10]==['1','0'],'Save not committed/clean')
            status=wire.ask('BTTEST1 STATUS',lambda r:any(s.startswith('BTPUBLISH1 NEXT 1 ') for s in r));need('BTTEST1 STATE IDLE' in status,'Final state not IDLE');result['final_state']='IDLE'
        result['passed']=True
    except Exception as error:result['error']=str(error);raise
    finally:
        if wire:wire.close();result['serial_closed']=not wire.wire.is_open
        (folder/'result.json').write_text(json.dumps(result,indent=2));print(json.dumps(result,indent=2))

def upload_readback():
    need(json.loads((OUT/'physical-postboot-save/result.json').read_text())['passed'],'No verified stopped Save')
    folder=OUT/'physical-upload-helper-readback';folder.mkdir(exist_ok=False);port,listing=w.ports();(folder/'ports.json').write_text(json.dumps(listing,indent=2))
    args=[sys.executable,'-m','platformio','run','-c',str(OUT/'helper.ini'),'-e','teensy41','-t','nobuild','-t','upload','--upload-port',port.device]
    (folder/'command.json').write_text(json.dumps(args,indent=2))
    with (folder/'upload.log').open('xb') as log:code=subprocess.run(args,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT).returncode
    (folder/'result.json').write_text(json.dumps(dict(passed=code==0),indent=2));need(code==0,'Upload uncertain; no retry')

def upload(name):
    prerequisite=OUT/('physical-preflight-connected/result.json' if name=='upload-helper' else 'physical-stage/result.json')
    need(prerequisite.exists() and json.loads(prerequisite.read_text())['passed'],'Verified identity/stage required')
    folder=OUT/('physical-'+name);folder.mkdir(exist_ok=False);port,listing=w.ports();(folder/'ports.json').write_text(json.dumps(listing,indent=2))
    args=['-c',str(OUT/'helper.ini'),'-e','teensy41'] if name=='upload-helper' else ['-e','teensy41_dev']
    args=[sys.executable,'-m','platformio','run',*args,'-t','nobuild','-t','upload','--upload-port',port.device]
    (folder/'command.json').write_text(json.dumps(args,indent=2))
    with (folder/'upload.log').open('xb') as log:code=subprocess.run(args,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT).returncode
    (folder/'result.json').write_text(json.dumps(dict(passed=code==0),indent=2));need(code==0,'Upload uncertain; no retry')

if __name__=='__main__':
    name=sys.argv[1]
    if name=='prepare':prepare()
    elif name=='upload-helper-readback':upload_readback()
    elif name.startswith('upload-'):upload(name)
    elif name.startswith('final-'):action(name)
    elif name in ('stage','edit','edit-confirmed-idle','checkpoint','reboot-export','postboot-save','verify-saved-file','final-current'):action(name)
    else:w.main()
