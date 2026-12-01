"""Focused developer receiver tests. Args: validator executable, valid BTT fixture."""
import sys,tempfile,unittest,struct
from pathlib import Path
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/bulk_usb'))
from production_download import validate_promote,DownloadVerifier
from production_link import encode,decode
VALIDATOR=Path(sys.argv[1]).resolve();FIXTURE=Path(sys.argv[2]).read_bytes();sys.argv=sys.argv[:1]
class ReceiverTests(unittest.TestCase):
 def test_valid_complete_result_and_prior_preservation_on_failures(self):
  with tempfile.TemporaryDirectory() as d:
   destination=Path(d)/'prior.btt';destination.write_bytes(b'prior-result')
   invalid=bytearray(FIXTURE);invalid[-1]^=1
   for data,reference,validator in [(bytes(invalid),FIXTURE,VALIDATOR),(bytes(invalid),bytes(invalid),VALIDATOR),(FIXTURE,FIXTURE,Path(d)/'missing.exe')]:
    with self.assertRaises((AssertionError,OSError)):validate_promote(data,reference,validator,destination)
    self.assertEqual(destination.read_bytes(),b'prior-result');self.assertEqual(list(Path(d).iterdir()),[destination])
   message=validate_promote(FIXTURE,FIXTURE,VALIDATOR,destination)
   self.assertIn('result=0',message);self.assertEqual(destination.read_bytes(),FIXTURE)
 def test_native_semantic_failure_preserves_previous_result(self):
  with tempfile.TemporaryDirectory() as d:
   destination=Path(d)/'prior.btt';destination.write_bytes(b'prior')
   # Fake native semantic rejection after envelope/CRC checks; no promotion.
   class Failed: returncode=5;stdout=b'invalid';stderr=b''
   with patch('production_download.subprocess.run',return_value=Failed()):
    with self.assertRaises(AssertionError):validate_promote(FIXTURE,FIXTURE,VALIDATOR,destination)
   self.assertEqual(destination.read_bytes(),b'prior')
 def test_busy_rejection_uses_new_identity_and_never_reopens_acceptance(self):
  v=DownloadVerifier.__new__(DownloadVerifier);v.records=[];v.busy=0;seen=[];waits=[]
  def request(kind,operation,body,flags):
   seen.append(operation);v.records.append(dict(operation=operation.hex(),kind=13 if len(seen)==1 else 5,value=9 if len(seen)==1 else 0,flags=flags,body=struct.pack('<IIIIIHHQ',0,0,0,0,0,1,0,0)))
  v.request=request;v.wait=lambda predicate: self.assertTrue(predicate());v.read=lambda interval:waits.append(interval)
  operation,response=v.open_current();self.assertEqual(response['kind'],5);self.assertEqual(v.busy,1)
  self.assertEqual(len(seen),2);self.assertNotEqual(seen[0],seen[1]);self.assertEqual(operation,seen[1]);self.assertEqual(len(waits),1)
 def test_invalid_busy_never_retries(self):
  v=DownloadVerifier.__new__(DownloadVerifier);v.records=[];v.busy=0;seen=[]
  def request(kind,operation,body,flags):
   seen.append(operation);v.records.append(dict(operation=operation.hex(),kind=13,value=9,flags=flags,body=b''))
  v.request=request;v.wait=lambda predicate:self.assertTrue(predicate());v.read=lambda interval:self.fail('Invalid Busy must not retry')
  with self.assertRaises(AssertionError):v.open_current()
  self.assertEqual(len(seen),1)
 def test_framing_keeps_window_fields_and_binary_bytes(self):
  packet=encode(7,bytes([2])*16,struct.pack('<I',512),bytes([3])*16,offset=512,value=2560)
  row=decode(packet[:-1]);self.assertEqual(row['offset'],512);self.assertEqual(row['value'],2560);self.assertEqual(row['body'],struct.pack('<I',512))
unittest.main()
