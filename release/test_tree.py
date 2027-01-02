"""Validate independent v1.0 process-plugin ZIPs."""
from pathlib import Path, PurePosixPath
import hashlib
import stat
import sys
from zipfile import ZipFile

import yaml


def fail(message):
    raise SystemExit(message)


def validate_manifest(manifest):
    required = ('id', 'name', 'version', 'kind', 'platform', 'arch', 'protocol', 'entry', 'actions')
    missing = [key for key in required if key not in manifest]
    if missing:
        fail(f'missing manifest fields: {", ".join(missing)}')
    if manifest['kind'] != 'process' or manifest['protocol'] != 1:
        fail('invalid process manifest')
    if manifest['platform'] != 'windows' or manifest['arch'] != 'x86_64':
        fail('invalid process target')
    entry = Path(manifest['entry'])
    if len(entry.parts) != 1 or entry.name != manifest['entry'] or entry.suffix.lower() != '.exe':
        fail('entry must be one executable file name')


def validate_zip(path):
    with ZipFile(path) as archive:
        names = archive.namelist()
        if 'plugin.yml' not in names:
            fail(f'{path.name}: missing plugin.yml')
        manifest = yaml.safe_load(archive.read('plugin.yml'))
        validate_manifest(manifest)
        allowed = {'plugin.yml', manifest['entry']}
        if manifest['id'] == 'sshfs':
            allowed.add('sshfs-io.exe')
        if set(names) != allowed:
            fail(f'{path.name}: unexpected files {sorted(set(names) - allowed)}')
        for item in archive.infolist():
            parts = PurePosixPath(item.filename).parts
            if item.filename.startswith(('/', '\\')) or '\\' in item.filename or '..' in parts:
                fail(f'{path.name}: unsafe path {item.filename!r}')
            if stat.S_ISLNK(item.external_attr >> 16):
                fail(f'{path.name}: symbolic link {item.filename!r}')
    return manifest


def main(directory):
    directory = Path(directory)
    files = sorted(directory.glob('*.zip'))
    if not files:
        fail('release directory has no ZIP files')
    ids = set()
    for path in files:
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        manifest = validate_zip(path)
        if manifest['id'] in ids:
            fail(f'duplicate plugin id {manifest["id"]}')
        ids.add(manifest['id'])
        print(f'PASS {path.name} id={manifest["id"]} sha256={digest}')
    print(f'PASS {len(files)} independent plugin ZIPs')


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) == 2 else 'target/dist')
