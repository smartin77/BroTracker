"""Source inputs covered by the dArkOS package manifest."""
import hashlib


BRIDGE_INPUTS = (
    'tools/alsa_bridge/main.cpp', 'tools/alsa_bridge/click_diagnostics.h',
    'tools/alsa_bridge/offline_runner.py', 'tools/alsa_bridge/analyze_clicks.py',
    'tools/alsa_bridge/offline_metadata.py', 'tools/alsa_bridge/prepare_offline.py',
    'tools/alsa_bridge/analyze_usbmon.py', 'tools/alsa_bridge/usbmon_capture.py',
    'tools/alsa_bridge/read_integrity.h', 'tools/alsa_bridge/analyze_read_integrity.py',
    'tools/alsa_bridge/capture_holdback.h',
)


def required_sources(repo):
    # Cover the shared protocol translation units and headers, including
    # workflow headers and the BTT, scheduler and playback dependencies.
    # This deliberately includes inactive sources in these directories so a
    # conditional production input is covered as soon as it is introduced.
    paths = {*BRIDGE_INPUTS, 'CMakeLists.txt'}
    for directory in ('src', 'ui/arkos', 'ui/sdl', 'libraries/scheduler/src',
                      'tools/btt', 'tools/bulk_usb'):
        paths.update(path.relative_to(repo).as_posix()
                     for path in (repo / directory).rglob('*')
                     if path.is_file() and path.suffix in ('.cpp', '.h', '.hpp', '.c', '.inl'))
    return sorted(paths)


def source_digest(path):
    return hashlib.sha256(path.read_bytes().replace(b'\r\n', b'\n')).hexdigest()


def verify_sources(repo, recorded):
    missing = set(required_sources(repo)) - recorded.keys()
    if missing:
        raise ValueError('Missing source provenance: ' + ', '.join(sorted(missing)))
    for name, digest in recorded.items():
        if source_digest(repo / name) != digest:
            raise ValueError('Stale source provenance: ' + name)
