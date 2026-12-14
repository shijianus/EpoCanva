"""Check the packaged Android artifacts without installing or selecting an IME."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/android'
SDK = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or
           Path(os.environ.get('LOCALAPPDATA', '')) / 'Android/Sdk')
TOOLS = SDK / 'build-tools/35.0.0'
ABI = {'arm64-v8a': 'AArch64', 'x86_64': 'Advanced Micro Devices X86-64'}
SYMBOLS = {'create', 'release', 'open', 'close', 'input', 'select', 'ack', 'previous'}


def require(value, reason):
    if not value:
        raise SystemExit(reason)


def run(*args):
    print('>', subprocess.list2cmdline(list(map(str, args))), flush=True)
    result = subprocess.run(args, stdout=subprocess.PIPE, encoding='utf-8', errors='replace')
    print('exit', result.returncode)
    result.check_returncode()
    return result.stdout


def verify_elf(apk, work):
    ndk = SDK / 'ndk/25.1.8937393/toolchains/llvm/prebuilt'
    readelf, = ndk.glob('*/bin/llvm-readelf' + ('.exe' if os.name == 'nt' else ''))
    libraries = {name for name in apk.namelist() if name.startswith('lib/')}
    require(libraries == {f'lib/{abi}/libepocanva_ime.so' for abi in ABI}, 'Unexpected packaged libraries')
    for abi, machine in ABI.items():
        library = work / (abi + '.so')
        library.write_bytes(apk.read(f'lib/{abi}/libepocanva_ime.so'))
        elf = run(readelf, '-h', '-d', '--dyn-syms', '--wide', library)
        require(re.search(r'Machine:\s+' + re.escape(machine), elf), 'ELF architecture mismatch')
        exports = set(re.findall(r'Java_org_epocanva_ime_NativeBridge_(\w+)', elf))
        require(exports == SYMBOLS, 'JNI export mismatch')
        needed = set(re.findall(r'Shared library: \[([^]]+)\]', elf))
        require(needed <= {'libc.so', 'libm.so', 'libdl.so'}, 'Unexpected shared dependency')
        print(abi, machine, sorted(exports), sorted(needed), hashlib.sha256(library.read_bytes()).hexdigest())


def verify_assets(apk):
    manifests = ROOT / 'data/manifests'
    pins = dict(re.findall(r'EPOCANVA_PACKAGE_FILE\("([^"]+)", "[^"]+", "([0-9a-f]{64})"',
                           (manifests / 'product-package-files.inc').read_text(encoding='utf-8')))
    unicode_pin = json.loads((manifests / 'unicode-grapheme.sources.json').read_text(encoding='utf-8'))
    pins['data/unicode/LICENSE.txt'] = unicode_pin['license_evidence']['sha256']
    expected = {'LICENSE', 'license-decision.json', 'data/unicode/LICENSE.txt',
                'data/backend/en/model.tsv', 'data/backend/en/abbreviations.tsv'}
    expected.update('data/backend/notices/tatoeba/' + name for name in (
        'cc-by-2.0-fr.html', 'en-model-attribution.jsonl', 'tatoeba-downloads-2026-11-02.html',
        'tatoeba-terms-of-use-2026-11-02.html'))
    require({n for n in apk.namelist() if n.startswith('assets/')} ==
            {'assets/' + name for name in expected}, 'Asset inventory mismatch')
    for name in sorted(expected):
        digest = hashlib.sha256(apk.read('assets/' + name)).hexdigest()
        require(digest == pins[name], 'Asset digest mismatch ' + name)
        print(name, digest)


def check(artifact, fixture):
    print(artifact.name, artifact.stat().st_size, 'bytes SHA256', hashlib.sha256(artifact.read_bytes()).hexdigest())
    signed = run('java', '-Duser.home=' + str(OUT / 'home'), '-Djava.io.tmpdir=' + str(OUT / 'tmp'),
                 '-jar', TOOLS / 'lib/apksigner.jar', 'verify', '--verbose', artifact)
    require('APK Signature Scheme v2): true' in signed, 'Missing APK v2 signature')
    run(TOOLS / 'zipalign', '-c', '-P', '16', '4', artifact)
    manifest = run(TOOLS / 'aapt', 'dump', 'xmltree', artifact, 'AndroidManifest.xml')
    require('uses-permission' not in manifest, 'Unexpected permission request')
    require(('org.epocanva.ime.test.EditorChecks' in manifest) == fixture, 'Fixture isolation failed')
    if not fixture:
        for item in ('org.epocanva.ime.EpoInputMethod', 'android.permission.BIND_INPUT_METHOD',
                     'android.view.InputMethod', 'android.view.im'):
            require(item in manifest, 'Missing IME registration ' + item)
        with zipfile.ZipFile(artifact) as apk, tempfile.TemporaryDirectory(dir=OUT / 'tmp') as tmp:
            verify_assets(apk)
            verify_elf(apk, Path(tmp))
    print('PASS v2 signature, 16 KiB zip alignment, no requested permissions, manifest')


if __name__ == '__main__':
    packages = OUT / 'app/outputs/apk'
    check(packages / 'debug/EpoCanva-debug.apk', False)
    check(packages / 'androidTest/debug/EpoCanva-debug-androidTest.apk', True)
