"""Build program-only ZIPs and a single resolved application tree."""
from pathlib import Path, PureWindowsPath
from zipfile import ZIP_DEFLATED, ZipFile
import hashlib
import json
import os
import re
import subprocess
import sys
import yaml


class ReleaseDumper(yaml.SafeDumper):
    """Indent sequence members under the parent key."""
    def increase_indent(self, flow=False, indentless=False):
        return super().increase_indent(flow, False)


def dump(doc):
    return yaml.dump(doc, Dumper=ReleaseDumper, indent=4, allow_unicode=True, sort_keys=False).encode()


def component(s):
    if (not isinstance(s, str) or not s or s != s.rstrip(' .') or PureWindowsPath(s).name != s
            or any(c in '<>:"/\\|?*' or ord(c) < 32 for c in s) or s.casefold() == 'plugin.yml'
            or re.fullmatch('con|prn|aux|nul|(?:com|lpt)[0-9]', s.split('.')[0], re.I)):
        raise ValueError(f'Invalid component {s!r}')
    return s


def tree(root):
    """Expand source references without reading another checkout; retain declared remote references."""
    builds, assets, active = {}, set(), set()

    def resolve(spec, parent, depth, covered=False):
        node = dict(spec)
        ref = node.pop('manifest', None)
        if ref and node.get('source'):
            if covered:
                raise ValueError('A local group ZIP cannot silently omit an external member')
            if ref != 'plugin.yml' and not component(ref).endswith('plugin.yml'):
                raise ValueError(ref)
            return dict(node, manifest=ref)
        if ref:
            file = (root / ref).resolve()
            if not file.name.endswith('plugin.yml') or not file.is_relative_to(root) or file in active:
                raise ValueError(f'Invalid reference {ref}')
            active.add(file)
            source = yaml.safe_load(file.read_bytes())
            node = {**source, **node}
            if 'entry' in node:
                node.setdefault('build', file.parent.relative_to(root).as_posix())
        key = node.get('id', '')
        if not re.fullmatch('[a-z0-9_-]{1,96}', key) or not node.get('name') or depth > 16:
            raise ValueError(f'Invalid node: {key}')
        path = parent + component(node.get('path', key)) + '/'
        if 'asset' in node:
            asset = component(node['asset']).casefold()
            if not asset.endswith('.zip') or asset in assets or not node.get('version'):
                raise ValueError(f'Invalid asset {asset}')
            assets.add(asset)
            covered = True
        if 'entry' in node:
            folder = (root / node.pop('build', '.')).resolve().relative_to(root).as_posix()
            if (not covered or node.get('platform') != 'windows' or node.get('arch') != 'x86_64'
                    or node.get('abi') != 1):
                raise ValueError(f'Unsupported or unpackaged entry {key}')
            builds[path] = (folder, component(node['entry']))
        if 'children' in node:
            node['children'] = children(node['children'], path, depth + 1, covered)
        elif 'entry' not in node:
            raise ValueError(f'Empty branch {key}')
        if ref:
            active.remove(file)
        return node

    def children(items, parent, depth, covered):
        nodes = [resolve(c, parent, depth, covered) for c in items]
        if (not nodes or len({n['id'] for n in nodes}) != len(nodes)
                or len({component(n.get('path', n['id'])).casefold() for n in nodes}) != len(nodes)):
            raise ValueError(f'ID or path collision under {parent}')
        return nodes

    doc = yaml.safe_load((root / 'plugin.yml').read_bytes())
    roots = [resolve(dict(manifest='plugin.yml'), '', 1)] if 'id' in doc else children(doc['children'], '', 1, False)
    return dict(children=roots), builds


def package(out, node, files):
    """Close a ZIP before hashing its final bytes; the hash only goes in the parent document."""
    asset = out / component(node['asset'])
    with ZipFile(asset, 'x', ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    with asset.open('rb') as stream:
        node['sha256'] = hashlib.file_digest(stream, 'sha256').hexdigest()


def bundle(archive, plan):
    doc, builds = tree(Path.cwd())
    target = Path(os.environ.get('CARGO_TARGET_DIR', 'target')).resolve()
    for directory in dict.fromkeys([*plan['build'], *(d for d, _ in builds.values())]):
        subprocess.run(['cargo', 'build', '--release', '--locked', '--target-dir', target,
                        '--manifest-path', Path(directory) / 'Cargo.toml'], check=True)
    build = target / 'release'
    files = {}
    for path, (directory, entry) in builds.items():
        for name in [entry, *plan.get('extra', {}).get(directory, [])]:
            files[path + component(name)] = (build / name).read_bytes()

    def publish(node, parent):
        prefix = parent + node.get('path', node['id']) + '/'
        if 'asset' in node:
            package(archive.parent, node, {k[len(prefix):]: v for k, v in files.items() if k.startswith(prefix)})
        for child in node.get('children', []):
            publish(child, prefix)

    for node in doc['children']:
        publish(node, '')
    doc.update(platform='windows', arch='x86_64')
    portable = {'plugins/' + k: v for k, v in files.items()}
    portable['data/plugin.yml'] = dump(doc)
    doc['bundle'] = dict(asset=archive.name)
    package(archive.parent, doc['bundle'], portable)
    with (archive.parent / 'plugin.yml').open('xb') as output:
        output.write(dump(doc))


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Usage: python release/package.py VERSION')
    plan = json.loads(Path('release/plan.json').read_bytes())
    out = Path('target/dist')
    out.mkdir(exist_ok=True, parents=True)
    if any(out.iterdir()):
        raise SystemExit('Use an empty target/dist to avoid publishing stale assets')
    bundle(out / f"{plan['repo']}-{sys.argv[1]}-windows-x64.zip", plan)
    if not (out / 'plugin.yml').is_file() or not any(x.suffix.casefold() == '.zip' for x in out.iterdir()):
        raise SystemExit('Release must contain plugin.yml and at least one ZIP')
