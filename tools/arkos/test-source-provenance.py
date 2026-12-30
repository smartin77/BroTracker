#!/usr/bin/env python3
"""Exercise the same source verifier used by the package preflight."""
import json
from pathlib import Path
import tempfile

from source_provenance import required_sources, verify_sources

repo = Path(__file__).resolve().parents[2]
manifest = json.loads((repo / 'deploy/arkos/bridge-clicks-artifacts.json').read_text())
recorded = manifest['source_sha256']
verify_sources(repo, recorded)
without_workflow = dict(recorded)
del without_workflow['src/ui/btt_save_workflow.cpp']
try:
    verify_sources(repo, without_workflow)
except ValueError as error:
    assert str(error) == 'Missing source provenance: src/ui/btt_save_workflow.cpp'
else:
    raise AssertionError('Accepted a package with missing Save workflow provenance')

with tempfile.TemporaryDirectory() as temporary:
    fixture = Path(temporary)
    for name in recorded:
        target = fixture / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes((repo / name).read_bytes())
    for name in ('src/ui/btt_load_workflow.cpp', 'src/bringup/binary_pattern.cpp',
                 'src/ui/binary_storage_host.h', 'tools/btt/foundation.cpp'):
        assert name in required_sources(fixture)
        target = fixture / name
        original = target.read_bytes()
        target.write_bytes(original + b'\n// Changed production input\n')
        try:
            verify_sources(fixture, recorded)
        except ValueError as error:
            assert str(error) == 'Stale source provenance: ' + name
        else:
            raise AssertionError('Accepted stale provenance for ' + name)
        target.write_bytes(original)
    verify_sources(fixture, recorded)
print('Production workflow, codec and header changes invalidate the package manifest')
