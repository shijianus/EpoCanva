"""Emit or verify the local Latin resource inventory. Never fetch or install data."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
STAGE = ROOT / 'build/latin/resources'
SOURCES = ROOT / 'data/manifests/backend-latin.sources.json'


def require(value, message):
    if not value:
        raise ValueError(message)


def checked(path, sha256, size=None):
    require(path.resolve() == path and path.is_relative_to(ROOT), 'redirected input')
    if size is not None:
        require(path.stat().st_size == size, f'wrong byte count for {path.name}')
    data = path.read_bytes()
    require(hashlib.sha256(data).hexdigest() == sha256, f'wrong SHA-256 for {path.name}')
    return data


def inventory():
    manifest = json.loads(SOURCES.read_bytes())
    require(manifest['format'] == 'epocanva-backend-latin-sources-v1' and
            manifest['distribution'] == 'PRODUCT_ACCEPTANCE_NOT_RUN' and
            manifest['runtime_network'] is False and ROOT / manifest['staging_root'] == STAGE,
            'invalid scope or staging root')
    locks = {}
    for name in ('hunspell', 'dictionaries', 'frequency'):
        row = manifest[name]
        locks[name] = json.loads(checked(ROOT / row['path'], row['sha256']))
    processor = manifest['dictionaries']
    checked(ROOT / processor['generator'], processor['generator_sha256'])
    freq = locks['frequency']
    checked(ROOT / freq['generator']['path'], freq['generator']['sha256'])
    dictionary = locks['dictionaries']
    models = {row['locale']: row for row in freq['languages']}
    bundles = []
    for row in dictionary['dictionaries']:
        tag = row['locale']
        model = models.pop(tag)
        require(tag in ('es-ES', 'de-DE') and row['package'] == 'dictionary-' + tag[:2] and
                model['output_path'] == f'build/latin/resources/{tag}/frequency.tsv',
                'inconsistent locale binding')
        files = []
        for ext in ('aff', 'dic'):
            spec = row['members']['package/index.' + ext]
            files.append(dict(path=spec['staged_as'], version=row['package'] + '@' + row['version'],
                              license=row['license']['selected_version'], bytes=spec['bytes'],
                              sha256=spec['sha256']))
        spec = model['artifact']
        files.append(dict(path='frequency.tsv', version=freq['source']['revision'],
                          license=freq['source']['upstream_content_license'],
                          bytes=spec['bytes'], sha256=spec['sha256']))
        for file in files:
            require(file['version'] and file['license'], 'missing resource metadata')
            checked(STAGE / tag / file['path'], file['sha256'], file['bytes'])
        bundles.append(dict(locale=tag, files=files))
    require(not models and len(bundles) == 2, 'expected two complete bundles')
    result = dict(format='epocanva-latin-stage-v1', distribution=manifest['distribution'],
                  hunspell=locks['hunspell']['hunspell']['revision'], bundles=bundles)
    return (json.dumps(result, sort_keys=True, indent=2) + '\n').encode('utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--write', action='store_true', help='write after staging both bundles')
    args = parser.parse_args()
    content = inventory()
    output = STAGE / 'manifest.json'
    if args.write:
        with tempfile.TemporaryDirectory(dir=STAGE) as directory:
            temp = Path(directory) / output.name
            temp.write_bytes(content)
            temp.replace(output)
    require(output.read_bytes() == content, 'missing or stale local inventory')
    print('Verified six local Latin resources. Inventory SHA-256', hashlib.sha256(content).hexdigest())


if __name__ == '__main__':
    try:
        main()
    except (KeyError, ValueError, TypeError, OSError) as exc:
        sys.exit(f'Latin inventory error: {exc}')
