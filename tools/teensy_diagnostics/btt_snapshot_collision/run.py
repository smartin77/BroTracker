"""Focused Windows physical verification; run from repo root with pyserial Python.
Reuses authorized board/reset/disposable state and verified fixture. No staging,
Save, format or deletion. Every serial handle closes in a finally block.
Evidence: build/btt-load-snapshot-collision (must already contain built images).
"""
import hashlib, importlib.util, json, re, subprocess, sys, time
from pathlib import Path
from serial.tools import list_ports

ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/btt-load-snapshot-collision'
sys.path.insert(0,str(ROOT/'tools/bulk_usb'))
from production_download import DownloadVerifier
spec=importlib.util.spec_from_file_location('existing_export_wire',ROOT/'tools/teensy_diagnostics/btt_export/run.py')
w=importlib.util.module_from_spec(spec);spec.loader.exec_module(w)
TOOL=Path('C:/Users/smartin/.platformio/packages/tool-teensy')
BOARD='17681760'
FIXTURE='BTT-export-19ab5c0b68/ordinary.btt'
VALIDATOR=ROOT/'build/production-bulk-download/host-release/BroTrackerBulkBttValidate.exe'

def command(args,label,timeout=45):
    (OUT/(label+'-command.json')).write_text(json.dumps(list(map(str,args)),indent=2))
    r=subprocess.run(list(map(str,args)),cwd=ROOT,capture_output=True,timeout=timeout)
    (OUT/(label+'.log')).write_bytes(r.stdout+r.stderr)
    return r

def upload(which,label):
    ports=[p for p in list_ports.comports() if p.vid==0x16c0]
    assert len(ports)==1 and ports[0].serial_number==BOARD and ports[0].pid==0x048a,'Wrong/missing/ambiguous board'
    env='teensy41' if which=='helper' else 'teensy41_dev'
    image=OUT/which/env/'firmware.hex'
    digest=hashlib.sha256(image.read_bytes()).hexdigest()
    command([TOOL/'teensy_reboot.exe','-s'],label+'-reboot',15)
    args=[TOOL/'teensy_loader_cli.exe','--mcu=imxrt1062','-v','-w',image]
    r=command(args,label)
    if r.returncode and b'error writing to Teensy' in r.stdout+r.stderr:
        r=command(args,label+'-halfkay-retry')
    assert r.returncode==0,'Upload failed: '+label
    time.sleep(.6)
    return digest

def stamp(which):
    data=(OUT/which/'teensy41_dev/firmware.elf').read_bytes()
    return re.search(rb'BTINS1 TUNINGBUILD 1 [^\x00\r\n]+',data).group().decode()

def inventory(label):
    folder=OUT/label;folder.mkdir(exist_ok=False);wire=None
    try:
        wire=w.Wire(folder)
        rows=wire.expect('INVENTORY','INVENTORIED',90)
        assert 'MEDIA 6f0303534441424310aa001504018b00 61076480 32' in rows
        files={};absent=[];data=None;name=None
        for row in rows:
            if row.startswith('ABSENT '):absent.append(row[7:])
            elif row.startswith('FILE '):
                _,name,size=row.split();size=int(size);data=bytearray()
            elif row.startswith('DATA '):
                _,at,encoded=row.split();assert int(at)==len(data);data.extend(bytes.fromhex(encoded))
            elif row=='END':
                assert len(data)==size
                target=folder/'files'/name.lstrip('/');target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
                files[name]=dict(bytes=size,sha256=hashlib.sha256(data).hexdigest());data=None
        assert data is None
        assert files['/'+FIXTURE]['sha256']=='a53cf9796886f3f389aee409cc7c011bd0c78203dc99fd03576c176e32a14468'
        record=dict(files=files,absent=absent)
        (folder/'inventory.json').write_text(json.dumps(record,indent=2));return record
    finally:
        if wire:wire.close()

def reproduce():
    folder=OUT/'physical-baseline-reproduction'
    v=DownloadVerifier(folder,BOARD,stamp('baseline'),VALIDATOR)
    try:
        v.open();v.legacy();v.query('BTTEST1 STOP','BTTEST1 STOPPED')
        at=len(v.lines);v.send_text('BTBTT1 LOAD 503 '+FIXTURE+'\n')
        v.wait(lambda:any(row.startswith(('BTBTT1 STATE 1 12 ','BTBTT1 STATE 1 11 ')) for row in v.lines[at:]),30)
        rows=v.lines[at:]
        assert any('snapshot-create-collision-or-io' in row or 'BTBTT1 STATE 1 11 ok ' in row for row in rows)
        v.query('BTTEST1 STATUS','BTTEST1 STATE IDLE');v.close();v.save(True)
    except Exception as e:
        v.save(False,repr(e));raise

def verify(label):
    v=DownloadVerifier(OUT/label,BOARD,stamp('fixed'),VALIDATOR,FIXTURE)
    try:v.run()
    except Exception as e:v.save(False,repr(e));raise
    else:v.save(True)
    return json.loads((OUT/label/'result.json').read_text())

def main():
    result=dict(passed=False,idle=False,serial_closed=True)
    try:
        if '--resume-after-baseline' in sys.argv:
            # Resume only after the retained single baseline request actually
            # completed. Never replay a mutation with uncertain completion.
            rows=(OUT/'physical-baseline-reproduction/lines.log').read_text()
            assert 'BTBTT1 STATE 1 11 ok ' in rows or 'BTBTT1 STATE 1 12 snapshot-create-collision-or-io' in rows
            before=json.loads((OUT/'physical-before/inventory.json').read_text())
            prior=OUT/'physical-result.json'
            (OUT/'initial-attempt-result.json').write_bytes(prior.read_bytes())
        else:
            upload('helper','upload-helper-before');before=inventory('physical-before')
            upload('baseline','upload-baseline');reproduce()
        assert any('/.btt-load/' in p for p in before['files']),'No positively occupied historical names'
        upload('fixed','upload-fixed-first')
        first=verify('physical-fixed-first');repeated=verify('physical-fixed-repeated')
        upload('helper','upload-helper-after');after=inventory('physical-after')
        for name,record in before['files'].items():assert after['files'].get(name)==record,'Changed pre-existing file: '+name
        for name in before['absent']:
            if '/.btt-load/' not in name:assert name in after['absent'],'Changed original/recovery artifact: '+name
        (OUT/'preservation-check.json').write_text(json.dumps(dict(passed=True,before=before,after=after),indent=2))
        digest=upload('fixed','upload-fixed-final')
        fresh=verify('physical-fixed-fresh-start')
        result.update(passed=True,installed='corrected normal teensy41_dev',hex_sha256=digest,
                      build=stamp('fixed'),idle=True,serial_closed=True,first=first,repeated=repeated,fresh_start=fresh)
    except Exception as e:
        result['error']=repr(e)
        # Restore the corrected NORMAL image, never leave the read-only helper installed.
        try:
            result['hex_sha256']=upload('fixed','restore-fixed-on-failure')
            v=DownloadVerifier(OUT/'physical-fallback-idle',BOARD,stamp('fixed'),VALIDATOR)
            try:v.open();v.legacy();v.query('BTTEST1 STATUS','BTTEST1 STATE IDLE');v.close();v.save(True)
            except Exception as err:v.save(False,repr(err));raise
            result.update(installed='corrected normal teensy41_dev',idle=True,serial_closed=True)
        except Exception as err:result.update(installed='UNKNOWN',restore_error=repr(err))
        raise
    finally:
        (OUT/'physical-result.json').write_text(json.dumps(result,indent=2));print(json.dumps(result,indent=2))

if __name__=='__main__':main()
