"""List WinMM endpoints, sound one test note, or test a bounded midiConnect route."""
import argparse
import ctypes as c
from ctypes import wintypes as w
import sys
import time
from contextlib import ExitStack


class Caps(c.Structure):
    _fields_ = [('manufacturer', w.WORD), ('product', w.WORD),
                ('version', w.DWORD), ('name', w.WCHAR * 32)]


class InputCaps(Caps):
    _fields_ = [('support', w.DWORD)]


class OutputCaps(Caps):
    _fields_ = [('technology', w.WORD), ('voices', w.WORD), ('notes', w.WORD),
                ('channels', w.WORD), ('support', w.DWORD)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('list', 'note', 'route'))
    parser.add_argument('--input-name', help='Exact Teensy name from list')
    parser.add_argument('--output-name', help='Exact FM-1 name from list')
    parser.add_argument('--seconds', type=int, default=30, metavar='SECONDS',
                        help='Route duration, 5-120 seconds')
    args = parser.parse_args()
    if not 5 <= args.seconds <= 120:
        parser.error('--seconds must be between 5 and 120')
    if args.mode != 'list' and (not args.output_name or 'FM-1' not in args.output_name.upper()):
        parser.error('Supply the exact FM-1 --output-name from list')
    if args.mode == 'route' and (not args.input_name or not
                                 any(name in args.input_name.lower() for name in ('teensy', 'brotracker'))):
        parser.error('Supply the exact Teensy --input-name from list')

    mm = c.WinDLL('winmm')
    callback_type = c.WINFUNCTYPE(None, w.HANDLE, w.UINT, c.c_size_t, c.c_size_t, c.c_size_t)
    signatures = {
        'midiInGetDevCapsW': [c.c_size_t, c.POINTER(InputCaps), w.UINT],
        'midiOutGetDevCapsW': [c.c_size_t, c.POINTER(OutputCaps), w.UINT],
        'midiInOpen': [c.POINTER(w.HANDLE), w.UINT, callback_type, c.c_size_t, w.DWORD],
        'midiOutOpen': [c.POINTER(w.HANDLE), w.UINT, c.c_size_t, c.c_size_t, w.DWORD],
        'midiInStart': [w.HANDLE],
        'midiInStop': [w.HANDLE],
        'midiInClose': [w.HANDLE],
        'midiOutClose': [w.HANDLE],
        'midiConnect': [w.HANDLE, w.HANDLE, c.c_void_p],
        'midiDisconnect': [w.HANDLE, w.HANDLE, c.c_void_p],
        'midiOutShortMsg': [w.HANDLE, w.DWORD],
        'midiInGetErrorTextW': [w.UINT, w.LPWSTR, w.UINT],
        'midiOutGetErrorTextW': [w.UINT, w.LPWSTR, w.UINT],
    }
    for name, signature in signatures.items():
        function = getattr(mm, name)
        function.argtypes = signature
        function.restype = w.UINT

    def call(name, *values):
        status = getattr(mm, name)(*values)
        if status:
            detail = c.create_unicode_buffer(256)
            lookup = mm.midiInGetErrorTextW if name.startswith('midiIn') else mm.midiOutGetErrorTextW
            lookup(status, detail, len(detail))
            raise RuntimeError(f'{name} failed: MMRESULT {status} (0x{status:x}) {detail.value}')
        print(f'{name}: MMRESULT 0', flush=True)

    def enumerate_devices(prefix, caps_type):
        endpoints = {}
        for index in range(getattr(mm, prefix + 'GetNumDevs')()):
            caps = caps_type()
            call(prefix + 'GetDevCapsW', index, c.byref(caps), c.sizeof(caps))
            print(f'{prefix} {index}: {caps.name!r} wMid={caps.manufacturer} wPid={caps.product}')
            endpoints[index] = caps.name
        return endpoints

    def select(endpoints, name):
        matches = [index for index, value in endpoints.items() if value == name]
        if len(matches) != 1:
            raise RuntimeError(f'Expected one endpoint named {name!r}, found {len(matches)}')
        return matches[0]

    events = []

    @callback_type
    def observe(_handle, message, _instance, data, stamp):
        if message == 0x3c3 and (data & 0xf0) in (0x80, 0x90) and len(events) < 1024:
            events.append((stamp, data & 0xffffff))

    inputs = enumerate_devices('midiIn', InputCaps)
    outputs = enumerate_devices('midiOut', OutputCaps)
    if args.mode == 'list':
        return
    output_id = select(outputs, args.output_name)
    input_id = select(inputs, args.input_name) if args.mode == 'route' else None
    source, destination = w.HANDLE(), w.HANDLE()
    with ExitStack() as cleanup:
        call('midiOutOpen', c.byref(destination), output_id, 0, 0, 0)
        cleanup.callback(call, 'midiOutClose', destination)
        if args.mode == 'note':
            print('Listen for the onset and release of MIDI note 60 on channel 1.', flush=True)
            cleanup.callback(call, 'midiOutShortMsg', destination, 0x003c80)
            call('midiOutShortMsg', destination, 0x403c90)
            time.sleep(2)
            return
        call('midiInOpen', c.byref(source), input_id, observe, 0, 0x30000)
        cleanup.callback(call, 'midiInClose', source)
        call('midiConnect', source, destination, None)
        cleanup.callback(call, 'midiDisconnect', source, destination, None)
        call('midiInStart', source)
        cleanup.callback(call, 'midiInStop', source)
        print(f'Route active for {args.seconds} seconds. Play and stop the isolated Teensy fixture now.',
              flush=True)
        time.sleep(args.seconds)
    for stamp, message in events:
        print(f'WinMM input {stamp} ms: {message.to_bytes(3, "little").hex(" ")}')
    print(f'Captured {len(events)} Teensy note messages (capture capped at 1024). '
          'Record FM-1 onset and release separately.')


if __name__ == '__main__':
    try:
        main()
    except (OSError, RuntimeError, KeyboardInterrupt) as error:
        print(error or 'Interrupted', file=sys.stderr)
        sys.exit(1)
