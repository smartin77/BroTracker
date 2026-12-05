"""Explicit identity-checked session checkpoint/reboot steps; no uncertain retries.
Reuses the verified export wire, uploader, staging and real-client workflow.
Each action owns a fresh evidence directory. Requires the exact dedicated card.
"""
import importlib.util,sys,json,re,hashlib,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
spec=importlib.util.spec_from_file_location('btt_export_workflow',ROOT/'tools/teensy_diagnostics/btt_export/run.py')
workflow=importlib.util.module_from_spec(spec);spec.loader.exec_module(workflow)
workflow.OUT=ROOT/'build/sd-session-complete-btt'
OUT=workflow.OUT
if (OUT/'physical-manifest.json').exists():
    workflow.MANIFEST=json.loads((OUT/'physical-manifest.json').read_text())
need=workflow.need

def identity(wire,result):
    rows=wire.ask('BTTEST1 HELLO',lambda rows:any(s.startswith('BTPUBLISH1 NEXT 1 ') for s in rows))
    need('BTTEST1 STATE IDLE' in rows,'Must be IDLE; no automatic STOP')
    facts=next(s.split() for s in rows if s.startswith('BTDEVICE1 FACTS 1 '))
    need(facts[3]==workflow.MANIFEST['expected_usb_serial'],'Board mismatch')
    stamp=re.search(rb'BTINS1 TUNINGBUILD 1 [^\x00\r\n]+',(ROOT/'.pio/build/teensy41_dev/firmware.elf').read_bytes()).group().decode()
    need(stamp in rows,'Normal running firmware differs from built image')
    route=facts[6] if facts[5]=='initialized' else 'bridge'
    wire.expect('BTAUDIO1 SET 1 '+route,'BTAUDIO1 SELECTED 1 '+route)
    wire.expect('BTBTT1 MEDIA 1',f"BTBTT1 MEDIA 1 {workflow.MANIFEST['expected_cid']} {workflow.MANIFEST['expected_sectors']} 32 64")
    result.update(board=facts[3],boot=facts[4],firmware=stamp,card=workflow.MANIFEST['expected_cid'])
    return rows,facts

def action(name):
    folder=OUT/('physical-'+name);folder.mkdir(exist_ok=False);wire=None;result=dict(action=name,passed=False)
    try:
        wire=workflow.Wire(folder)
        if name=='verify-saved-file':
            info=wire.expect('INFO','IDENTIFIED');need(f"MEDIA {workflow.MANIFEST['expected_cid']} {workflow.MANIFEST['expected_sectors']} 32" in info,'Wrong card')
            rows=wire.expect('DUMP','DUMPED',30);data=bytearray()
            need('RECOVERY 0 0' in rows,'Unexpected explicit BTT recovery siblings')
            for line in rows:
                if line.startswith('DATA '):
                    _,offset,encoded=line.split();need(int(offset)==len(data),'Dump offset');data.extend(bytes.fromhex(encoded))
            need(data==(OUT/'hardware-input/rewritten.btt').read_bytes(),'Original destination differs from golden BTT Rewrite')
            (folder/'saved-original.btt').write_bytes(data);result.update(bytes=len(data),sha256=hashlib.sha256(data).hexdigest())
        else:
            hello,facts=identity(wire,result)
            if name=='checkpoint':
                stage=json.loads((OUT/'physical-stage/result.json').read_text());need(stage['passed'],'No verified stage')
                need(all(' absent' in s for s in stage['legacy']),'Prior session/recovery state needs separate review')
                wire.expect('BTSTORE1 READY 1','BTSTORE1 READY 1')
                wire.expect('BTSTORE1 SAVE 2 1 6 1 0','BTSTORE1 RESULT 1 save ok 0',45)
                rows=wire.ask('BTTEST1 HELLO',lambda r:any(s.startswith('BTPUBLISH1 NEXT 1 ') for s in r))
                need('BTSESSION1 VIEW 1 1 6 1 0' in rows,'Snapshot view mismatch')
                lineage=next(s for s in rows if s.startswith('BTSESSION1 LINEAGE 1 '));need(lineage.split()[3]=='1','Checkpoint lineage not durable')
                result['lineage']=lineage
            elif name=='reboot-export':
                checkpoint=json.loads((OUT/'physical-checkpoint/result.json').read_text());need(checkpoint['passed'],'No successful checkpoint')
                need('BTSTORE1 RESULT 1 session-boot ok 0' in hello,'SD session boot did not succeed')
                need('BTSESSION1 VIEW 1 1 6 1 0' in hello,'Boot view lost')
                need(checkpoint['lineage'] in hello,'Boot lineage lost')
                need(any(s.startswith('BTBTT1 STATE 1 11 session-restored ') for s in hello),'No admitted complete SD session')
                wire.close();wire=None
                target=folder/'windows-btx';executable=ROOT/'deploy/windows/BroTrackerTerminal.exe'
                args=[str(executable),'--export-btt',str(target),workflow.MANIFEST['expected_usb_serial'],facts[4]]
                (folder/'command.json').write_text(json.dumps(args,indent=2))
                need(subprocess.run(args,cwd=ROOT,timeout=200).returncode==0,'Actual-client export failed')
                data=(target/'exported.btt').read_bytes();need(data==(OUT/'hardware-input/input.btt').read_bytes(),'Fresh-boot full document changed')
                result.update(bytes=len(data),sha256=hashlib.sha256(data).hexdigest(),executable_sha256=hashlib.sha256(executable.read_bytes()).hexdigest())
                check=folder/'after-export';check.mkdir();wire=workflow.Wire(check);identity(wire,result)
            elif name=='postboot-save':
                need(json.loads((OUT/'physical-reboot-export/result.json').read_text())['passed'],'Fresh boot export not verified')
                rows=wire.ask('BTBTT1 SAVE 1 1',lambda r:any(s.startswith('BTBTT1 SAVED 1 1 ') for s in r),45)
                saved=next(s for s in rows if s.startswith('BTBTT1 SAVED 1 1 ')).split()
                need(saved[4]=='saved' and saved[8:10]==['1','0'],'Explicit Save not committed/clean')
            status=wire.ask('BTTEST1 STATUS',lambda rows:any(s.startswith('BTPUBLISH1 NEXT 1 ') for s in rows))
            need('BTTEST1 STATE IDLE' in status,'Final state is not IDLE');result['final_state']='IDLE'
        result['passed']=True
    except Exception as error:result['error']=str(error);raise
    finally:
        if wire:wire.close();result['serial_closed']=not wire.wire.is_open
        (folder/'result.json').write_text(json.dumps(result,indent=2));print(json.dumps(result,indent=2))

def upload_helper_readback():
    need(json.loads((OUT/'physical-postboot-save/result.json').read_text())['passed'],'No confirmed stopped Save')
    folder=OUT/'physical-upload-helper-readback';folder.mkdir(exist_ok=False)
    result=dict(passed=False)
    try:
        port,listing=workflow.ports();(folder/'ports.json').write_text(json.dumps(listing,indent=2))
        command=[sys.executable,'-m','platformio','run','-c',str(OUT/'helper.ini'),'-e','teensy41','-t','nobuild','-t','upload','--upload-port',port.device]
        (folder/'command.json').write_text(json.dumps(command,indent=2))
        with (folder/'upload.log').open('xb') as log:completed=subprocess.run(command,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
        need(completed.returncode==0,'Upload uncertain; no automatic retry');result['passed']=True
    finally:(folder/'result.json').write_text(json.dumps(result,indent=2))

if __name__=='__main__':
    name=sys.argv[1]
    if name=='prepare':
        workflow.prepare()
        (OUT/'helper-source/main.cpp').write_text(Path(__file__).with_name('physical.cpp').read_text())
        command=['g++','-std=c++17','-O2','-I.',str(Path(__file__).with_name('fixture.cpp')),'tools/btt/foundation.cpp','-o',str(OUT/'hardware-input/golden.exe')]
        with (OUT/'golden-build.log').open('xb') as log:built=subprocess.run(command,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
        need(built.returncode==0,'Golden fixture build failed')
        need(subprocess.run([str(OUT/'hardware-input/golden.exe'),str(OUT/'hardware-input')],cwd=ROOT).returncode==0,'Golden Rewrite failed')
    elif name=='upload-helper-readback':upload_helper_readback()
    elif name in ('checkpoint','reboot-export','postboot-save','verify-saved-file'):action(name)
    else:workflow.main()
