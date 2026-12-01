"""Focused authorized Windows retirement verification; run from repo root.
Reuses CID-checked read-only inventory, uploader and complete download validator.
No staging, named Save, card format, benchmark or host delivery refresh.
"""
import importlib.util,json,hashlib,subprocess,sys,time
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/btt-private-file-retirement'
spec=importlib.util.spec_from_file_location('collision_hardware',ROOT/'tools/teensy_diagnostics/btt_snapshot_collision/run.py')
h=importlib.util.module_from_spec(spec);spec.loader.exec_module(h);h.OUT=OUT

def expected_tempo(bpm):
    target=OUT/f'expected-{bpm}.btt'
    r=h.command([OUT/'expected.exe',ROOT/'build/btt-export/hardware-input/input.btt',str(bpm),target],f'expected-{bpm}')
    assert r.returncode==0
    return target.read_bytes()

class Verifier(h.DownloadVerifier):
    def query(self,command,prefix):
        if command.startswith('BTBTT1 LOAD '):self.settled()
        return super().query(command,prefix)
    def settled(self,count=None):
        deadline=time.monotonic()+40
        while True:
            at=len(self.lines);self.send_text('BTBTT1 STATUS\n')
            self.wait(lambda:any(x.startswith('BTBTT1 PRIVATE 1 ') for x in self.lines[at:]),5)
            row=next(x for x in self.lines[at:] if x.startswith('BTBTT1 PRIVATE 1 ')).split()
            code,pending,kept=map(int,row[3:]);assert code!=5,'Cleanup IO: preserve evidence, do not replay'
            if code==0 and pending==0:
                assert count is None or kept==count,(row,count)
                self.kept=kept;return
            assert time.monotonic()<deadline,'Cleanup did not settle'
            self.read(.05)
    def legacy_export(self,identifier):
        self.settled();return super().legacy_export(identifier)

def verify(label):
    v=Verifier(OUT/label,h.BOARD,h.stamp('fixed'),h.VALIDATOR,h.FIXTURE)
    try:
        v.run();assert v.kept==1
    except Exception as e:v.save(False,repr(e));raise
    else:v.save(True)
    return json.loads((OUT/label/'result.json').read_text())

def edits(label='physical-edits'):
    v=Verifier(OUT/label,h.BOARD,h.stamp('fixed'),h.VALIDATOR)
    try:
        v.open();v.legacy();v.query('BTTEST1 STOP','BTTEST1 STOPPED');v.settled(1)
        original=(ROOT/'build/btt-export/hardware-input/input.btt').read_bytes()
        for i,bpm in enumerate([15000,15100,15200]):
            rows=v.query('BTTEMPO1 GET 1','BTTEMPO1 STATE 1 ')
            row=next(x.split() for x in rows if x.startswith('BTTEMPO1 STATE 1 '));identifier=int(row[5])
            v.query(f'BTTEMPO1 SET 1 {identifier} {bpm}',f'BTTEMPO1 APPLIED 1 {identifier}')
            # Export snapshots the accepted overlay and releases its pin at END.
            reference,generation,embedded=v.legacy_export(10+i)
            (v.out/f'edited-{bpm}.btt').write_bytes(reference)
            expected=expected_tempo(bpm);assert reference==expected,'Edited bytes differ from host rewriter'
            (v.out/f'edited-{bpm}.btt').write_bytes(reference);v.settled(2)
        v.enter();v.download(reference,generation,embedded);v.download(reference,generation,embedded)
        v.settled(2);v.query('BTTEST1 STATUS','BTTEST1 STATE IDLE');v.close();v.save(True)
        return hashlib.sha256(reference).hexdigest()
    except Exception as e:v.save(False,repr(e));raise

def preservation(before,after,edited_hash):
    old={n:r for n,r in before['files'].items() if '/.btt-load/' in n}
    retained={n:r for n,r in after['files'].items() if '/.btt-load/' in n}
    assert len(retained)==2,retained
    # Process-domain filenames may be exclusively re-created after a prior boot's
    # file was retired. A matching pathname alone is not historical retention.
    assert edited_hash in {r['sha256'] for r in retained.values()}
    assert before['files']['/'+h.FIXTURE]['sha256'] in {r['sha256'] for r in retained.values()},'Selected backup differs'
    for name,record in before['files'].items():
        if '/.btt-load/' in name:continue
        assert after['files'].get(name)==record,'Changed named/session file: '+name
        assert (OUT/'physical-before/files'/name.lstrip('/')).read_bytes()==(OUT/'physical-after/files'/name.lstrip('/')).read_bytes()
    for name in before['absent']:
        if '/.btt-load/' not in name:assert name in after['absent']
    record=dict(passed=True,before=before,after=after,original_private_count=len(old),
        old_names_now_absent=sorted(set(old)-set(retained)),recreated_selected_names=sorted(set(old)&set(retained)),
        intermediate_private_count=len(retained),exact_named_and_session_bytes=True)
    (OUT/'preservation-check.json').write_text(json.dumps(record,indent=2));return record

def finish_existing():
    # Resume AFTER the retained repeated/edited operations and both inventories
    # completed. No uncertain request is replayed, and no new helper upload.
    result=dict(passed=False,idle=False,serial_closed=True)
    try:
        for label in ['physical-first-resumed-3','physical-repeated-resumed-3','physical-edits-resumed-3']:
            assert json.loads((OUT/label/'result.json').read_text())['passed']
        before=json.loads((OUT/'physical-before/inventory.json').read_text());after=json.loads((OUT/'physical-after/inventory.json').read_text())
        edited=(OUT/'physical-edits-resumed-3/edited-15200.btt').read_bytes()
        assert edited==expected_tempo(15200)
        checked=preservation(before,after,hashlib.sha256(edited).hexdigest())
        digest=h.upload('fixed','upload-current-final');fresh=verify('physical-current-final')
        result.update(passed=True,installed='corrected normal teensy41_dev',hex_sha256=digest,build=h.stamp('fixed'),
            idle=True,serial_closed=True,fresh_start=fresh,final_private_count=1,selected_private_backups=0,
            unresolved_cleanup_failure=None,old_names_now_absent=len(checked['old_names_now_absent']))
    finally:
        (OUT/'prior-result-before-final.json').write_bytes((OUT/'physical-result.json').read_bytes())
        (OUT/'physical-result.json').write_text(json.dumps(result,indent=2));print(json.dumps(result,indent=2))

def main():
    result=dict(passed=False,idle=False,serial_closed=True)
    resume=next((x for x in sys.argv[1:] if x.startswith('--resume')),None)
    suffix=('-resumed-'+resume.split('=',1)[1] if '=' in (resume or '') else '-resumed') if resume else ''
    try:
        # Reuse the already built, read-only helper unchanged.
        target=OUT/'helper/teensy41';target.mkdir(parents=True,exist_ok=True)
        target.joinpath('firmware.hex').write_bytes((ROOT/'build/btt-load-snapshot-collision/helper/teensy41/firmware.hex').read_bytes())
        resumed=resume is not None
        if resumed:
            # The retained first LOAD was positively rejected while boot cleanup
            # was active; there was no admitted uncertain mutation to replay.
            assert 'BTBTT1 ERROR retained-tune-or-load-busy' in (OUT/'physical-first/lines.log').read_text()
            (OUT/('prior-result'+suffix+'.json')).write_bytes((OUT/'physical-result.json').read_bytes())
            before=json.loads((OUT/'physical-before/inventory.json').read_text())
        else:
            h.upload('helper','upload-helper-before');before=h.inventory('physical-before')
        h.upload('fixed','upload-fixed-first'+suffix)
        first=verify('physical-first'+suffix);repeated=verify('physical-repeated'+suffix);edited_hash=edits('physical-edits'+suffix)
        h.upload('helper','upload-helper-after');after=h.inventory('physical-after')
        old={n:r for n,r in before['files'].items() if '/.btt-load/' in n}
        retained={n:r for n,r in after['files'].items() if '/.btt-load/' in n}
        assert len(retained)==2,retained
        assert edited_hash in {r['sha256'] for r in retained.values()}
        assert before['files']['/'+h.FIXTURE]['sha256'] in {r['sha256'] for r in retained.values()},'Selected backup differs'
        for name,record in before['files'].items():
            if '/.btt-load/' in name:continue
            assert after['files'].get(name)==record,'Changed named/session file: '+name
            assert (OUT/'physical-before/files'/name.lstrip('/')).read_bytes()==(OUT/'physical-after/files'/name.lstrip('/')).read_bytes()
        for name in before['absent']:
            if '/.btt-load/' not in name:assert name in after['absent']
        checked=preservation(before,after,edited_hash)
        digest=h.upload('fixed','upload-fixed-final');fresh=verify('physical-fresh-start')
        result.update(passed=True,installed='corrected normal teensy41_dev',hex_sha256=digest,build=h.stamp('fixed'),
            idle=True,serial_closed=True,first=first,repeated=repeated,fresh_start=fresh,
            final_private_count=1,selected_private_backups=0,unresolved_cleanup_failure=None,old_names_now_absent=len(checked['old_names_now_absent']))
    except Exception as e:
        result['error']=repr(e)
        try:
            result['hex_sha256']=h.upload('fixed','restore-normal-on-failure'+suffix)
            v=Verifier(OUT/('physical-fallback-idle'+suffix),h.BOARD,h.stamp('fixed'),h.VALIDATOR)
            try:v.open();v.legacy();v.query('BTTEST1 STOP','BTTEST1 STOPPED');v.query('BTTEST1 STATUS','BTTEST1 STATE IDLE');v.close();v.save(True)
            except Exception as err:v.save(False,repr(err));raise
            result.update(installed='corrected normal teensy41_dev',idle=True,serial_closed=True)
        except Exception as err:result.update(installed='UNKNOWN',restore_error=repr(err))
        raise
    finally:
        (OUT/'physical-result.json').write_text(json.dumps(result,indent=2));print(json.dumps(result,indent=2))

if __name__=='__main__':
    if '--finish' in sys.argv:finish_existing()
    else:main()
