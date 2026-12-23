"""Generate private Plus warmup recipes. Reference captures only score the result."""
import argparse
from collections import Counter, defaultdict
from hashlib import sha256
import json
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import time
import zlib

from recipes import compile_stages, recipes

# pipeline.cpp kBlendFactors and kBlendEquations, in PICA order.
FACTORS = (0, 1, 768, 769, 774, 775, 770, 771, 772, 773, 32769, 32770, 32771, 32772)
OPS = (32774, 32778, 32779, 32775, 32776)
FIELDS = 'mode cull depth write blend sr dr sa da eq ae mask'.split()


def layouts(spec):
    """ASSUMPTION: mesh type signatures predict packable(). Test against live layout bits."""
    sweep = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'material-sweep.py'))
    files, read = sweep['romfs_files'](spec)
    result = defaultdict(set)
    for path, offset, size in files:
        if not path.endswith(('.zar', '.zsi', '.cmb')):
            continue
        for model, data in sweep['file_models'](path, read(offset, size)):
            def word(at):
                return struct.unpack_from('<I', data, at)[0]

            def short(at):
                return struct.unpack_from('<H', data, at)[0]

            def chunk(at, tag):
                if data[at:at+4] != tag:
                    raise ValueError((path, model, at, tag))
                return at

            root = chunk(word(0x30), b'sklm')
            meshes = chunk(root + word(root + 8), b'mshs')
            shapes = chunk(root + word(root + 12), b'shp ')
            for i in range(word(meshes + 8)):
                mesh = meshes + 16 + 4*i
                shape, material = short(mesh), data[mesh+2]
                if shape >= word(shapes+8) or material >= word(word(40)+8):
                    raise ValueError((path, model, mesh))
                desc = chunk(shapes + short(shapes + 16 + 2*shape), b'sepd')
                # Position, normal, colour, UV0, UV1/2, bone indices and weights.
                types = tuple(word(desc + 44 + 28*j) for j in range(8))
                active = short(desc + 10)
                expected = (0x1406, 0x1400, 0x1401, 0x1402, None, None, 0x1401, 0x1401)
                packed = all(not (active >> j & 1) or t == expected[j]
                             for j, t in enumerate(types))
                result[path, model, material].add(int(packed))
    return result


def fixed(k, test, write, depth, blend, unknown_alpha):
    if k not in (1, 3) or test not in (0, 1) or write not in (0, 1) or not 512 <= depth <= 519:
        raise ValueError(('unsupported CMB state', k, test, write, depth))
    factors = tuple(FACTORS[blend >> shift & 15] for shift in range(16, 32, 4))
    return (4, int(k == 1), depth if test else 519, write if test else 0,
            int(blend != 0x01010000), *factors, OPS[blend & 255], OPS[blend >> 8 & 255],
            7 if unknown_alpha else 15)


def code_reader(path):
    """Read the template tables in the ELF32 load segments checked by shader-list."""
    data = Path(path).read_bytes()
    start, = struct.unpack_from('<I', data, 28)
    stride, count = struct.unpack_from('<HH', data, 42)
    segments = [struct.unpack_from('<5I', data, start + i*stride) for i in range(count)]

    def read(address, fmt):
        for kind, offset, base, _, length in segments:
            if kind == 1 and base <= address and address + struct.calcsize(fmt) <= base + length:
                return struct.unpack_from(fmt, data, offset + address - base)
        raise ValueError(f'no template data at {address:#x}')
    return read


def template_state(read, address):
    # sub_003FB5EC selects the primitive. sub_003FB9AC dispatches to
    # 0040FB94 (cull), 0040FBC8 (blend) and 0040FC34 (depth).
    flags, blend, depth = read(address + 0x1c, '<IHH')
    if blend > 3 or depth > 3:
        raise ValueError(f'unknown template state at {address:#x}')
    writes = read(0x4e0870, '<4I')
    compares = read(0x4e0880, '<4I')
    mode = 4 if flags & 0x20 else 5
    compare = 519 if depth == 2 else compares[depth]
    factors = (1, 0, 1, 0, 32774, 32774)
    if blend:
        sr, dr, eq, sa, da, ae = read(0x4e07e0 + 36*blend + 4, '<3H2x3H')
        factors = sr, dr, sa, da, eq, ae
    return (mode, int(not flags & 4), compare, writes[depth], int(bool(blend)), *factors, 15)


def candidates(rows, mesh, sources, read):
    normal, baseline, expanded = set(), set(), set()
    rank = Counter()
    origins = defaultdict(list)
    archives = defaultdict(set)
    for line in rows.splitlines():
        key, archive, model, index, *values = line.split('\t')
        override, k, test, write, depth, blend, alpha, va = map(int, values)
        layouts_seen = mesh[archive, model, int(index)]
        origin = dict(archive=archive, model=model, material=int(index), override=override,
                      layouts=sorted(layouts_seen))
        origins[key].append(origin)
        fog = 'pica_fog(prev)' in sources[key]
        if not archive:
            if va:
                origin.update(template=hex(va), template_state=template_state(read, va))
            # Keep post-holdout template evidence separate from the frozen ranking.
            if fog:
                continue
            # ASSUMPTION: common effect strips in the first five routes. Code
            # materials can change after construction. Prefer unpacked strips.
            for cull in (0, 1):
                for compare in (513, 519):
                    for dst in (1, 771):
                        state = (5, cull, compare, 0, 1, 770, dst, 770, dst, 32774, 32774, 15)
                        expanded.add((state, 0, key))
                        rank[state, 0, key] += 48 if cull else 24
            # Additional strip layouts and reverse subtraction seen on the
            # original routes. Only code-derived combiners qualify.
            for state, p in [
                    ((5, 1, 519, 0, 1, 770, 771, 770, 771, 32774, 32774, 15), 1),
                    ((5, 1, 519, 1, 1, 770, 771, 770, 771, 32774, 32774, 15), 1),
                    ((5, 1, 519, 1, 0, 1, 0, 1, 0, 32774, 32774, 15), 0),
                    ((5, 1, 513, 0, 1, 770, 1, 770, 1, 32779, 32779, 15), 0)]:
                expanded.add((state, p, key))
                rank[state, p, key] += 18
            continue
        state = fixed(k, test, write, depth, blend, alpha)
        origin['state'] = state
        for p in (0, 1):
            default = (*state[:3], 0 if override else state[3], *state[4:])
            job = default, p, key
            baseline.add(job)
            if not override:
                normal.add(job)
            # ASSUMPTION: both values of renderer settings +0x1ba can occur under
            # override. Restrict changes to materials with depth testing.
            for w in ((0, 1) if override and test else (state[3],)):
                job = (*state[:3], w, *state[4:]), p, key
                if p in layouts_seen:
                    expanded.add(job)
                    archives[archive].add(job)
                    # ASSUMPTION: repeated uses and shared UI assets are
                    # better boot candidates than rare override states.
                    weight = 4 if archive.startswith('/actor/') else 2
                    if archive.startswith(('/misc/', '/kankyo/')) and not fog:
                        weight = 32
                    if archive.startswith(('/actor/zelda_keep.', '/actor/zelda_link_', '/actor/menu_')):
                        weight = 24
                    rank[job] += weight if override else 4 * weight
    # ASSUMPTION: static code templates can draw unpacked, including with fog.
    # Append only novel jobs so the independently tested boot order is stable.
    for key, records in origins.items():
        for r in records:
            if 'template_state' in r:
                rank.setdefault((r['template_state'], 0, key), 0)
    return origins, normal, baseline, expanded, rank, archives


def write_jobs(path, jobs, vertex, sources):
    with path.open('wb') as out:
        for state, packed, key in jobs:
            out.write(struct.pack('<14i', 0, *state, packed))
            for text in (vertex, sources[key]):
                data = text.encode('ascii')
                out.write(struct.pack('<I', len(data)))
                out.write(data)


def score_snapshot(path, vertex, keys, rank, selected, spirv=None):
    """Read-only play-cache.h diagnostics. Learned jobs may span several sessions."""
    with path.open('rb') as stream:
        data = stream.read((16 << 20) + 1)
    if not 68 < len(data) <= 16 << 20 or zlib.crc32(data[4:]) != int.from_bytes(data[:4], 'little'):
        raise ValueError(f'{path}: bad snapshot size or CRC')
    offset = 68

    def take(size):
        nonlocal offset
        offset += size
        if offset > len(data):
            raise ValueError(f'{path}: truncated snapshot')
        return data[offset-size:offset]

    stages = [[], []]
    matches = [0, 0]
    for i, stage in enumerate(stages):
        count, = struct.unpack('<I', take(4))
        if count > 1536:
            raise ValueError(f'{path}: invalid stage count')
        for _ in range(count):
            length, words = struct.unpack('<II', take(8))
            text = take(length).decode('ascii')
            code = take(4*words)
            if (not text.startswith('#version 310 es\n') or '\0' in text or words < 5
                    or not code.startswith(struct.pack('<I', 0x07230203))):
                raise ValueError(f'{path}: invalid cached shader')
            key = keys.get(text) if i else ('main' if text == vertex else None)
            stage.append(key)
            if key and spirv:
                filename = key + ('.frag.spv' if i else '.vert.spv')
                matches[i] += (spirv/filename).read_bytes() == code
    if (len(data)-offset) % 64 or len(data)-offset > 256*64:
        raise ValueError(f'{path}: invalid learned records')
    jobs = []
    for _, *state, packed, v, f in struct.iter_unpack('<16I', data[offset:]):
        if packed > 1 or v >= len(stages[0]) or f >= len(stages[1]):
            raise ValueError(f'{path}: invalid learned indices')
        key = stages[1][f] if stages[0][v] else None
        jobs.append((tuple(state), packed, key))
    return dict(path=str(path), identity=data[4:68].decode('ascii'), learned=len(jobs),
                stages=list(map(len, stages)), unknown_sources=[s.count(None) for s in stages],
                spirv_matches=matches if spirv else None,
                resident=sum(job in selected for job in jobs),
                catalog=sum(job in rank for job in jobs),
                missing=[job for job in jobs if job not in rank])


def import_materials(build, rom, code, out):
    """Use the same revision check and ELF writer as the game import."""
    tool = build/'romtool'
    result = subprocess.check_output([tool, 'check', rom], text=True).strip()
    if not result.startswith('CHECK: ok '):
        raise ValueError(result)
    info = json.loads(subprocess.check_output([tool, 'list', rom, '--json']))
    if info['product_code'] != 'CTR-P-AQEE':
        raise ValueError('Vulkan template addresses require USA Rev 1 (CTR-P-AQEE)')
    spec = result.removeprefix('CHECK: ok ')
    with tempfile.TemporaryDirectory(dir=out) as work:
        subprocess.run([tool, 'elf', rom, '--out', work], check=True, stdout=subprocess.DEVNULL)
        image = Path(work)/'code.elf'
        if code and code.read_bytes() != image.read_bytes():
            raise ValueError('supplied code.elf differs from ROM import')
        raw = subprocess.check_output([build/'shader-list', spec, '--code', image, '--materials'])
        return spec, raw, code_reader(image)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('rom')
    parser.add_argument('output', type=Path)
    parser.add_argument('--build', type=Path, default=Path('build'))
    parser.add_argument('--code', type=Path, help='also check an existing imported code.elf')
    parser.add_argument('--limit', type=int, default=768, choices=range(1, 769), metavar='1..768')
    parser.add_argument('--archive', action='append', default=[],
                        help='prioritize this exact RomFS path within the same boot limit')
    parser.add_argument('--spirv', action='store_true')
    parser.add_argument('--snapshot', action='append', type=Path, default=[],
                        help='score learned variants from a private Plus vulkan.bin')
    parser.add_argument('--reference', action='append', default=[])
    args = parser.parse_args()
    start = time.monotonic()
    out = args.output.resolve()
    if not out.is_relative_to(Path('build').resolve()):
        parser.error('private output must be under build/')
    out.mkdir(parents=True, exist_ok=True)
    spec, raw, read = import_materials(args.build, args.rom, args.code, out)
    rows, vertex, *parts, end = raw.decode().split('\0')
    sources = {part[:16]: part[16:] for part in parts}
    if end or not vertex or not parts or len(sources) != len(parts):
        raise ValueError('invalid shader-list export')
    origins, normal, baseline, expanded, rank, archives = candidates(
        rows, layouts(spec), sources, read)
    if origins.keys() != sources.keys():
        raise ValueError('incomplete origin map')
    preferred = set()
    for path in args.archive:
        if path not in archives:
            parser.error(f'no material jobs for {path}')
        preferred.update(archives[path])
    ordered = sorted(rank, key=lambda job: (job not in preferred, -rank[job], job))
    selected = ordered[:args.limit]
    write_jobs(out/'boot.bin', selected, vertex, sources)
    (out/'sources.bin').write_bytes('\0'.join([vertex, *parts, '']).encode())
    (out/'origins.json').write_text(json.dumps(origins))
    (out/'catalog.json').write_text(json.dumps(ordered))
    indices = {job: i for i, job in enumerate(ordered)}
    shards = {name: sorted(indices[job] for job in jobs) for name, jobs in archives.items()}
    (out/'archives.json').write_text(json.dumps(shards))
    stats = dict(catalog=len(ordered), archives=len(shards), priority=args.archive,
                 priority_jobs=len(preferred), fragments=len(sources),
                 normal=len(normal), baseline=len(baseline),
                 expanded=len(expanded), boot=len(selected), boot_fragments=len({j[2] for j in selected}),
                 vertex=sha256(vertex.encode()).hexdigest(), fields=FIELDS,
                 no_mesh=sum(not r['layouts'] and bool(r['archive']) for rs in origins.values() for r in rs),
                 seconds=time.monotonic()-start, groups=[])
    direct = {key: {tuple(r['state']) for r in rows if r['archive'] and not r['override']}
              for key, rows in origins.items()}
    templates = {(tuple(r['template_state']), key) for key, records in origins.items()
                 for r in records if 'template_state' in r}
    stats['unassigned'] = sorted(sources.keys() - {k for s, p, k in ordered})
    stats.update(template_states=len(templates), unique=sum(len(x) == 1 for x in direct.values()),
                 ambiguous=sum(len(x) > 1 for x in direct.values()),
                 no_normal=sum(not x for x in direct.values()),
                 boot_bytes=(out/'boot.bin').stat().st_size,
                 catalog_fragments=len({j[2] for j in ordered}),
                 fixed_counts=Counter(state for state, _, _ in ordered).most_common())
    if args.spirv:
        before = time.monotonic()
        stats['spirv_bytes'] = compile_stages(out, sources)
        stats['spirv_seconds'] = time.monotonic() - before
    print(json.dumps({k: v for k, v in stats.items() if k != 'fixed_counts'}))
    # Only now read any captures. Match exact text for both stages.
    keys = {source: key for key, source in sources.items()}
    seen = set()
    for path in args.reference:
        current = set(recipes(path))
        group = current - seen
        seen.update(current)
        jobs = {(s, p, keys.get(f) if v == vertex else None) for s, p, (v, f) in group}
        if len(jobs) != len(group) or any(j[2] is None for j in jobs):
            raise ValueError(f'{path}: unknown shader source')
        counts = Counter(s for s, p, k in jobs)
        matches = {name: len(jobs.intersection(pool)) for name, pool in
                   [('normal', normal), ('baseline', baseline), ('expanded', expanded),
                    ('catalog', rank), ('boot', selected)]}
        info = dict(path=path, variants=len(jobs), fragments=len({k for s, p, k in jobs}),
                    fixed=len(counts), **matches)
        info['percent'] = {name: 100 * n / len(jobs) if jobs else None
                           for name, n in matches.items()}
        info.update(template_matches=sum((s, k) in templates for s, p, k in jobs),
                    missing=len(jobs)-matches['catalog'], extra=len(rank)-matches['catalog'],
                    boot_missing=len(jobs)-matches['boot'], boot_extra=len(selected)-matches['boot'],
                    source_bytes=sum(map(len, {t for _, _, pair in group for t in pair})))
        print(json.dumps(info))
        info.update(states=counts.most_common(), variants_detail=[
            dict(state=dict(zip(FIELDS, s)), packed=p, fragment=k, normal_states=len(direct[k]),
                 normal=(s, p, k) in normal, boot=(s, p, k) in selected,
                 expanded=(s, p, k) in expanded, catalog=(s, p, k) in rank) for s, p, k in sorted(jobs)])
        stats['groups'].append(info)
    stats['snapshots'] = [score_snapshot(path, vertex, keys, rank, set(selected),
                                         out/'spirv' if args.spirv else None)
                          for path in args.snapshot]
    (out/'coverage.json').write_text(json.dumps(stats, indent=2))


if __name__ == '__main__':
    main()
