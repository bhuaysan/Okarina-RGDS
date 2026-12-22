"""Synthetic material and template checks. Run from the repository root."""
from collections import defaultdict
from pathlib import Path
import json
import runpy
import subprocess
import shutil
import sys
import struct
import zlib
import tempfile

directory = Path('tools/linux/vulkan')
sys.path.insert(0, str(directory))
tool = runpy.run_path(str(directory/'rom-recipes.py'))
fixed = tool['fixed']
opaque = (4, 1, 513, 1, 0, 1, 0, 1, 0, 32774, 32774, 15)
assert fixed(1, 1, 1, 513, 0x01010000, 0) == opaque
assert fixed(3, 0, 1, 513, 0x01760000, 1) == (
    4, 0, 519, 0, 1, 770, 771, 1, 0, 32774, 32774, 7)
try:
    fixed(2, 1, 1, 513, 0x01010000, 0)
except ValueError:
    pass
else:
    raise AssertionError('unsupported cull accepted')


def read(address, fmt):
    return {0x101c: (0x24, 1, 2), 0x4e0870: (1, 0, 0, 1),
            0x4e0880: (513, 513, 513, 519),
            0x4e0808: (770, 771, 32774, 770, 771, 32774)}[address]


assert tool['template_state'](read, 0x1000) == (
    4, 0, 519, 0, 1, 770, 771, 770, 771, 32774, 32774, 15)
mesh = defaultdict(set)
mesh['/actor/a', 'model', 0].add(1)
src = {'key': '#version 310 es\n// fragment\n'}
rows = '\n'.join(f'key\t/actor/a\tmodel\t0\t{override}\t1\t1\t1\t513\t{blend}\t0\t0'
                 for override, blend in enumerate([0x01010000, 0x01760000]))
origins, normal, baseline, expanded, rank, archives = tool['candidates'](rows, mesh, src, read)
assert len(origins['key']) == 2 and len(normal) == 2 and len(baseline) == 4
assert len(rank) == 3 and expanded == archives['/actor/a'] == set(rank)
assert all(p == 1 for _, p, _ in rank)
assert {s[3] for s, _, _ in rank if s[4]} == {0, 1}
with tempfile.TemporaryDirectory() as work:
    path = Path(work)/'boot.bin'
    vertex = '#version 310 es\n// vertex\n'
    tool['write_jobs'](path, rank, vertex, src)
    assert list(tool['recipes'](path)) == [(s, p, (vertex, src[k])) for s, p, k in rank]
    # Boot recipes must be a strict ordered prefix of the same catalogue.
    import recipes
    root = Path(work)
    key = 'f' * 16
    (root/'sources.bin').write_bytes((vertex + '\0' + key + src['key'] + '\0').encode())
    jobs = [(s, p, key) for s, p, _ in rank]
    catalog = root/'catalog.json'
    catalog.write_text(json.dumps(jobs))
    tool['write_jobs'](path, list(rank)[:1], vertex, src)
    command = [sys.executable, directory/'recipes.py', '--catalog', root]
    result = subprocess.check_output(command, text=True)
    assert result.startswith('#define PLAY_RESIDENT_COUNT 1\n')
    assert result.count('  {{0,') == len(jobs)
    assert len(list(recipes.catalogue(root))) == 3
    for bad, reason in [(jobs[::-1], 'prefix'), (jobs * 2, 'Duplicate'),
                        ([(opaque, 2, key)], 'Invalid catalogue state'),
                        (jobs * 1400, '4096')]:
        catalog.write_text(json.dumps(bad))
        check = subprocess.run(command, capture_output=True, text=True)
        assert check.returncode and reason in check.stderr, check.stderr
    snapshot = root/'vulkan.bin'
    body = b'a' * 64
    for stage in [vertex, src['key']]:
        body += struct.pack('<III', 1, len(stage), 5) + stage.encode()
        body += struct.pack('<5I', 0x07230203, 0, 0, 0, 0)
    body += struct.pack('<16I', 0, *opaque, 1, 0, 0)
    snapshot.write_bytes(struct.pack('<I', zlib.crc32(body)) + body)
    score = tool['score_snapshot']
    args = snapshot, vertex, {src['key']: 'key'}, rank, set()
    info = score(*args)
    assert info['catalog'] == 1 and not info['resident'] and not info['missing']
    snapshot.write_bytes(snapshot.read_bytes()[:-1])
    try:
        score(*args)
    except ValueError as error:
        assert 'CRC' in str(error)
    else:
        raise AssertionError('truncated snapshot accepted')
    # Different original sources can share Vulkan code after tag removal.
    if shutil.which('glslangValidator'):
        vertex = '#version 310 es\nvoid main() { gl_Position = vec4(0.0); }\n'
        prefix = '#version 310 es\nlayout(location = 0) out vec4 pica_colour;\n'
        fragments = {}
        for i, (enabled, colour) in enumerate([(False, 1), (True, 1), (False, 0)]):
            tag = 'uniform float pica_tag_value;\n' if enabled else ''
            fragments[f'{i:016x}'] = (prefix + tag +
                'void main() {\n  vec4 prev = vec4(%d.0);\n  pica_colour = prev;\n}\n' % colour)
        (root/'sources.bin').write_bytes((vertex + '\0' + ''.join(
            k + v + '\0' for k, v in fragments.items())).encode())
        variants = [(opaque, 1, k) for k in fragments]
        catalog.write_text(json.dumps(variants))
        tool['write_jobs'](path, variants[:1], vertex, fragments)
        result = subprocess.check_output(command + ['--precompile'], text=True)
        assert 'boot_order[] = {0,2,1};' in result
        assert result.count('static const uint32_t module') == 2
        assert result.count(', module0,') == 2 and result.count(', module1,') == 1
print('PASS rom-recipes')
