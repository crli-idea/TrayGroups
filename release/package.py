"""Build independent v1.0 process-plugin ZIPs."""
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo
import hashlib
import json
import os
import re
import subprocess
import sys

import yaml


def dump(document):
    return yaml.safe_dump(document, allow_unicode=True, sort_keys=False, indent=4).encode()


def version_from_tag(value):
    version = value.removeprefix('v')
    if not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+', version):
        raise SystemExit('VERSION must be a semantic version or a v-prefixed tag')
    return version


def load_plugin(path, expected_version):
    manifest_path = path / 'plugin.yml'
    document = yaml.safe_load(manifest_path.read_bytes())
    required = ('id', 'name', 'version', 'kind', 'platform', 'arch', 'protocol', 'entry', 'actions')
    missing = [key for key in required if key not in document]
    if missing:
        raise SystemExit(f'{manifest_path}: missing {", ".join(missing)}')
    if str(document['version']) != expected_version:
        raise SystemExit(f'{manifest_path}: version does not match the release tag')
    if document['kind'] != 'process' or document['platform'] != 'windows' or document['arch'] != 'x86_64':
        raise SystemExit(f'{manifest_path}: unsupported process target')
    if document['protocol'] != 1:
        raise SystemExit(f'{manifest_path}: unsupported protocol')
    entry = Path(document['entry'])
    if len(entry.parts) != 1 or entry.name != document['entry'] or entry.suffix.lower() != '.exe':
        raise SystemExit(f'{manifest_path}: entry must be one executable file name')
    if not isinstance(document['actions'], dict) or not document['actions']:
        raise SystemExit(f'{manifest_path}: actions must be a non-empty mapping')
    ui = document.get('ui')
    if ui:
        if ui.get('kind') not in {'native', 'web', 'both'}:
            raise SystemExit(f'{manifest_path}: invalid ui.kind')
        for key in ('open', 'close', 'url'):
            if key in ui and ui[key] not in document['actions']:
                raise SystemExit(f'{manifest_path}: ui.{key} is not declared in actions')
    return document


def write_zip(path, files):
    with ZipFile(path, 'x', ZIP_DEFLATED) as archive:
        for name, data in files.items():
            info = ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            info.compress_type = ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data)


def package(root, output, plugin, target, version):
    directory = root / plugin['path']
    manifest = load_plugin(directory, version)
    files = {'plugin.yml': dump(manifest)}
    files[manifest['entry']] = (target / 'release' / manifest['entry']).read_bytes()
    for name in plugin.get('extra', []):
        files[name] = (target / 'release' / name).read_bytes()
    asset = output / plugin['asset']
    write_zip(asset, files)
    digest = hashlib.sha256(asset.read_bytes()).hexdigest()
    print(f'{asset.name} sha256={digest}')


def main(tag):
    root = Path.cwd()
    plan = json.loads((root / 'release/plan.json').read_bytes())
    version = version_from_tag(tag)
    if str(plan.get('version')) != version:
        raise SystemExit('Tag and release/plan.json versions must match')
    output = root / 'target/dist'
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        raise SystemExit('Use an empty target/dist to avoid publishing stale assets')
    target = Path(os.environ.get('CARGO_TARGET_DIR', 'target')).resolve()
    plugins = plan.get('plugins', [])
    if not plugins:
        raise SystemExit('release/plan.json has no plugins')
    built = set()
    for plugin in plugins:
        for directory in [*plugin.get('build_first', []), plugin['build']]:
            if directory in built:
                continue
            subprocess.run(
                ['cargo', 'build', '--release', '--locked', '--target-dir', target,
                 '--manifest-path', Path(directory) / 'Cargo.toml'],
                check=True,
            )
            built.add(directory)
        package(root, output, plugin, target, version)
    if not list(output.glob('*.zip')):
        raise SystemExit('Release must contain at least one ZIP')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Usage: python release/package.py VERSION')
    main(sys.argv[1])
