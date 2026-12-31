"""Build the release tree from plugin.yml and hash each finished ZIP once."""
from pathlib import Path, PureWindowsPath
from zipfile import ZIP_DEFLATED, ZipFile
import hashlib
import json
import os
import subprocess
import sys
import yaml


def component(name):
    if (not isinstance(name, str) or not name or name != name.rstrip(" .")
            or PureWindowsPath(name).name != name or any(c in '<>:"/\\|?*' or ord(c) < 32 for c in name)):
        raise ValueError(f"Invalid path component: {name!r}")
    return name


def tree(root, plan):
    """Resolve repository-local manifests; install paths are relative to the parent node."""
    apps, markers, seen, ids = {}, {}, set(), set()

    assets = {plan.get('core', {}).get('asset', '').casefold()}

    def read(ref):
        if Path(ref).is_absolute() or '..' in Path(ref).parts:
            raise ValueError(f"Expected repository-relative manifest: {ref}")
        file = (root / ref).resolve(strict=True)
        if file.name != 'plugin.yml' or not file.is_relative_to(root) or file in seen:
            raise ValueError(f"Invalid or repeated manifest: {ref}")
        seen.add(file)
        return file, yaml.safe_load(file.read_bytes())

    def visit(spec, parent, depth):
        folder = component(spec['path'])
        path = parent + folder + '/'
        if 'manifest' in spec:
            if set(spec) != {'manifest', 'path'}:
                raise ValueError(f"Ambiguous reference: {path}")
            file, item = read(spec['manifest'])
        else:
            file, item = main, spec
        if 'children' in item:
            if depth >= 16 or not item.get('name') or set(item) - {'name', 'path', 'children'}:
                raise ValueError(f"Invalid group: {path}")
            markers[path + 'group.yml'] = yaml.safe_dump({'name': item['name']}, allow_unicode=True).encode()
            return dict(name=item['name'], path=folder, children=children(item, path, depth + 1))
        if file == main and spec is not doc:
            raise ValueError(f"Expected a child manifest: {path}")
        key = item['id']
        if key == plan.get('core', {}).get('id') or key in ids or item['platform'] != 'windows' or item['abi'] != 1:
            raise ValueError(f"Duplicate ID or incompatible plugin: {key}")
        ids.add(key)
        meta = item.get('metadata', {})
        asset = component(meta.get('distribution.asset', key + '.zip'))
        if not asset.endswith('.zip') or asset.casefold() in assets:
            raise ValueError(f"Invalid asset: {asset}")
        assets.add(asset.casefold())
        node = dict(id=key, name=item['name'], version=item['version'], path=folder,
                    source=meta['distribution.source'], asset=asset)
        directory = file.parent.relative_to(root).as_posix()
        extra = plan.get('extra', {}).get(directory, [])
        apps[directory] = (path, node, file, [component(n) for n in [item['entry'], *extra]])
        return node

    def children(group, parent, depth):
        nodes = [visit(child, parent, depth) for child in group['children']]
        names = {n['path'].casefold() for n in nodes}
        if not nodes or len(names) != len(nodes) or (parent and names & {'app', 'group.yml'}):
            raise ValueError(f"Missing children or conflicting paths under {parent}")
        return nodes

    main, doc = read('plugin.yml')
    if 'entry' in doc:
        doc['path'] = component(doc['id'])
    roots = children(doc, '', 0) if set(doc) == {'children'} else [visit(doc, '', 0)]
    return roots, apps, markers


def digest(file):
    with file.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def bundle(archive, plan):
    roots, apps, markers = tree(Path.cwd(), plan)
    target = Path(os.environ.get('CARGO_TARGET_DIR', 'target')).resolve()
    for directory in [*plan['build'], *apps]:
        subprocess.run(['cargo', 'build', '--release', '--locked', '--target-dir', target,
                        '--manifest-path', Path(directory) / 'Cargo.toml'], check=True)
    build = target / 'release'
    index = dict(platform='windows', arch='x86_64', children=roots)

    with ZipFile(archive, 'x', ZIP_DEFLATED) as full:
        def package(node, files, prefix):
            asset = archive.parent / node['asset']
            with ZipFile(asset, 'x', ZIP_DEFLATED) as part:
                for name, data in files.items():
                    part.writestr(name, data)
                    full.writestr(prefix + name, data)
            node['sha256'] = digest(asset)

        for name, data in markers.items():
            full.writestr('plugins/' + name, data)
        for path, node, manifest, binaries in apps.values():
            files = {'app/plugin.yml': manifest.read_bytes()}
            for name in binaries:
                files['app/' + name] = (build / name).read_bytes()
            package(node, files, 'plugins/' + path)
    index['bundle'] = dict(asset=archive.name, sha256=digest(archive))
    (archive.parent / 'index.yml').write_text(
        yaml.safe_dump(index, allow_unicode=True, sort_keys=False), encoding='utf8', newline='\n')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Usage: python release/package.py VERSION')
    plan = json.loads(Path('release/plan.json').read_bytes())
    out = Path('target/dist')
    out.mkdir(exist_ok=True, parents=True)
    if any(out.iterdir()):
        raise SystemExit('Use an empty target/dist to avoid publishing stale assets')
    bundle(out / f"{plan['repo']}-{sys.argv[1]}-windows-x64.zip", plan)
