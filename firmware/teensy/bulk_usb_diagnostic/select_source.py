"""Isolated CDC diagnostic; preserve descriptor profile and existing core patches."""
from pathlib import Path
import hashlib
Import("env")
root=Path(env.subst("$PROJECT_DIR"))
env.Replace(PROJECT_SRC_DIR=str(root/"firmware/teensy/bulk_usb_diagnostic"))
framework=Path(env.PioPlatform().get_package_dir("framework-arduinoteensy"))
source=framework/"cores/teensy4/usb_serial.c"
data=source.read_bytes()
if hashlib.sha256(data).hexdigest()!="a675e0479e27cbad3a8e0fa6b918020af5b0f8894be43ebc495832995f5d842c":
    raise RuntimeError("Review diagnostic serial admission against changed core")
text=data.decode()
anchor="int usb_serial_write_buffer_free(void)"
assert text.count(anchor)==1
text=text.replace(anchor,(root/"firmware/teensy/bulk_usb_diagnostic/serial_tx.inc").read_text()+"\n"+anchor)
target=Path(env.subst("$BUILD_DIR"))/"core-patches/diagnostic_usb_serial.c"
target.parent.mkdir(parents=True,exist_ok=True)
if not target.exists() or target.read_text()!=text:target.write_text(text)
def replace(node):
    if Path(node.srcnode().get_abspath()).resolve()==source.resolve():return env.File(str(target))
    return node
env.AddBuildMiddleware(replace)
env.Append(LINKFLAGS=["-Wl,-Map,"+env.subst("$BUILD_DIR")+"/firmware.map"])
