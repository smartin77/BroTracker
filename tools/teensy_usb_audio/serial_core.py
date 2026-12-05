"""Version-locked current-head CDC admission; installed core/descriptors immutable."""
from pathlib import Path
import hashlib
def prepare_serial(framework,build):
    source=Path(framework)/"cores/teensy4/usb_serial.c"
    data=source.read_bytes()
    if hashlib.sha256(data).hexdigest()!="a675e0479e27cbad3a8e0fa6b918020af5b0f8894be43ebc495832995f5d842c":
        raise RuntimeError("Review CDC admission against changed USB core")
    helper=(Path(__file__).parents[2]/"firmware/teensy/bulk_usb_diagnostic/serial_tx.inc").read_text().replace("brotracker_diag_serial_try_write","brotracker_serial_try_write")
    text=data.decode();anchor="int usb_serial_write_buffer_free(void)";assert text.count(anchor)==1
    text=text.replace(anchor,helper+"\n"+anchor)
    target=Path(build)/"core-patches/production_usb_serial.c";target.parent.mkdir(parents=True,exist_ok=True)
    if not target.exists() or target.read_text()!=text:target.write_text(text)
    return source.resolve(),target
