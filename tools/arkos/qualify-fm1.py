#!/usr/bin/env python3
"""Offline FM-1 qualification. Requires the adjacent midi-connect.py and ALSA tools."""
import argparse
from datetime import datetime
import importlib.util
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('midi_connect', Path(__file__).with_name('midi-connect.py'))
midi = importlib.util.module_from_spec(spec)
spec.loader.exec_module(midi)

FM_PORT = 'M-VAVE FM-1 MIDI 1'
ENV = dict(os.environ, LC_ALL='C')


def mark(message):
    uptime = Path('/proc/uptime').read_text().split()[0]
    print(f'{datetime.now().astimezone().isoformat()} uptime={uptime}s {message}', flush=True)


def collect(command):
    print('$ ' + ' '.join(command), flush=True)
    try:
        subprocess.run(command, env=ENV, timeout=5, check=True)
    except (OSError, subprocess.SubprocessError) as error:
        print(error, flush=True)


def snapshot():
    mark('Initial snapshot')
    for command in (('uname', '-a'), ('lsusb',), ('lsusb', '-t'), ('amidi', '-l'),
                    ('aconnect', '-i'), ('aconnect', '-o'), ('aconnect', '-l'),
                    ('cat', '/proc/asound/cards')):
        collect(command)
    for node in sorted(Path('/sys/bus/usb/devices').glob('*')):
        fields = {}
        for name in ('idVendor', 'idProduct', 'product', 'speed', 'busnum', 'devnum', 'bMaxPower'):
            path = node / name
            if path.is_file():
                fields[name] = path.read_text().strip()
        if 'idVendor' in fields:
            print(node.name, fields)


def endpoint(listing, name, client, direction, expected_usb):
    address = midi.discover(listing, name)
    number = address.split(':')[0]
    if not re.search(r"^client " + number + r": '" + re.escape(client) +
                     r"' \[type=kernel(?:,|\])", listing, re.M):
        raise RuntimeError(f'{address} is outside expected kernel client {client}')
    identity = midi.identity(listing, address)
    if 'usb' not in identity:
        card = midi.raw_card(name, direction, midi.raw_listing())
        if card is not None:
            # Feed the verified raw card mapping through the shared sysfs identity reader.
            with_card = re.sub(r"(^client " + number + r": .*?\[type=kernel)(\])",
                               lambda match: match[1] + f',card={card}]', listing, flags=re.M)
            identity = midi.identity(with_card, address)
    usb = identity.get('usb', {})
    if (usb.get('idVendor'), usb.get('idProduct')) != expected_usb:
        raise RuntimeError(f'{address} lacks verified USB identity {expected_usb}: {identity}')
    return address, usb


def endpoints(listing):
    return (
        endpoint(listing, midi.SOURCE, 'BroTracker USB audio', 'I', ('16c0', '048a')),
        endpoint(listing, FM_PORT, 'M-VAVE FM-1', 'O', ('4d4a', '4155')),
    )


def has_subscriptions(listing, address, label):
    client = None
    current = None
    for line in listing.splitlines():
        header = re.match(r'^client (\d+):', line)
        port = re.match(r"^\s+(\d+) '", line)
        if header:
            client = header[1]
            current = None
        elif port:
            current = f'{client}:{port[1]}'
        elif current == address and line.strip().startswith(label):
            return True
    return False


def observe(source, seconds):
    with subprocess.Popen(['stdbuf', '-oL', 'aseqdump', '-p', source], env=ENV) as monitor:
        mark(f'{seconds}s capture window. Play and stop the isolated Teensy fixture.')
        try:
            monitor.wait(timeout=seconds)
            raise RuntimeError(f'aseqdump exited early ({monitor.returncode})')
        except subprocess.TimeoutExpired:
            pass
        finally:
            if monitor.poll() is None:
                monitor.send_signal(signal.SIGINT)
                try:
                    monitor.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    monitor.kill()
            mark('Capture window closed')


def run_test(seconds, direct):
    for command in ('stdbuf', 'aseqdump'):
        if shutil.which(command) is None:
            raise RuntimeError(f'Missing {command}; no subscription attempted')
    directory = midi.runtime_directory()
    midi.prepare_directory(directory)
    with_lock = midi.lock_keeper(directory)
    if with_lock is None:
        raise RuntimeError('MIDI Connect owns the keeper lock. End its session before testing.')
    with with_lock:
        source = midi.discover(midi.aconnect('-i'), midi.SOURCE)
        destination = midi.discover(midi.aconnect('-o'), FM_PORT)
        listing = midi.aconnect('-l')
        identities = endpoints(listing)
        if (source, destination) != tuple(address for address, _ in identities):
            raise RuntimeError('ALSA addresses changed during discovery')
        if (has_subscriptions(listing, source, 'Connecting To:') or
                has_subscriptions(listing, destination, 'Connected From:')):
            raise RuntimeError('A source or destination subscription already exists')
        mark(f'Verified endpoints {identities}')
        if not direct:
            mark('Source-only control. FM-1 stays attached without a subscription.')
            observe(source, seconds)
            return
        mark(f'Route request {source} -> {destination}')
        midi.aconnect(source, destination)
        try:
            listing = midi.aconnect('-l')
            print(listing, flush=True)
            if endpoints(listing) != identities or not midi.connected(listing, source, destination):
                raise RuntimeError('Route verification failed')
            mark('Direct ALSA subscription verified')
            observe(source, seconds)
        finally:
            listing = midi.aconnect('-l')
            if midi.connected(listing, source, destination):
                if endpoints(listing) != identities:
                    raise RuntimeError('Endpoint identity changed. Inspect subscriptions manually.')
                midi.aconnect('-d', source, destination)
                print('Removed test subscription')
            print(midi.aconnect('-l'))


def interrupt(_signal, _frame):
    raise KeyboardInterrupt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('snapshot', 'observe', 'route'))
    parser.add_argument('--delay', type=int, choices=range(301), default=0,
                        metavar='SECONDS', help='Wait 0-300 seconds for USB changes')
    parser.add_argument('--seconds', type=int, choices=range(5, 121), default=45,
                        metavar='SECONDS', help='Capture duration, 5-120 seconds')
    args = parser.parse_args()
    base = Path.home() / 'BroTracker' / 'diagnostics'
    base.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix='fm1-', dir=str(base)))
    print(run, flush=True)
    signal.signal(signal.SIGHUP, signal.SIG_IGN)
    signal.signal(signal.SIGTERM, interrupt)
    with (run / 'qualification.log').open('w', buffering=1) as log:
        os.dup2(log.fileno(), sys.stdout.fileno())
        os.dup2(log.fileno(), sys.stderr.fileno())
        print(f'{args.mode}, delay {args.delay}s', flush=True)
        try:
            time.sleep(args.delay)
            snapshot()
            if args.mode != 'snapshot':
                try:
                    run_test(args.seconds, direct=args.mode == 'route')
                finally:
                    mark('Final ALSA and kernel snapshot')
                    collect(('aconnect', '-l'))
                    collect(('dmesg', '--color=never'))
        except (OSError, RuntimeError, KeyboardInterrupt) as error:
            print(error or 'Interrupted', flush=True)
            return 1
        finally:
            sys.stdout.flush()
            os.fsync(log.fileno())
    return 0


if __name__ == '__main__':
    sys.exit(main())
