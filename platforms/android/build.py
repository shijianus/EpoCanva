"""Offline Android builds. Run with python -I from a clean or incremental checkout."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/android'
SDK = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or
           Path(os.environ.get('LOCALAPPDATA', '')) / 'Android/Sdk')
NDK = SDK / 'ndk/25.1.8937393'
ANDROID = ROOT / 'platforms/android'
JAVA = ANDROID / 'src/main/java/org/epocanva/ime'
RESOURCES = ROOT / 'build/product-resources/product/data/backend/en'
ABIS = ('arm64-v8a', 'x86_64')


def run(*args):
    cmd = [str(x) for x in args]
    print('>', subprocess.list2cmdline(cmd), flush=True)
    code = subprocess.run(cmd, cwd=ROOT).returncode
    print('exit', code, flush=True)
    if code:
        raise SystemExit(code)


def tool(name):
    on_path = shutil.which(name)
    if on_path:
        return Path(on_path)
    vs = Path(os.environ.get('ProgramFiles', '')) / 'Microsoft Visual Studio'
    found = sorted(vs.glob('2022/*/Common7/IDE/CommonExtensions/Microsoft/CMake/**/' + name + '.exe'))
    if not found:
        raise SystemExit('Missing ' + name + ' on PATH')
    return found[-1]


def build(abi):
    cmake = tool('cmake')
    dest = OUT / abi
    options = []
    if abi == 'host' and os.name == 'nt':
        options = ['-G', 'Visual Studio 17 2022', '-A', 'x64']
    elif abi != 'host':
        options = ['-G', 'Ninja', '-DCMAKE_MAKE_PROGRAM=' + tool('ninja').as_posix(),
                   '-DCMAKE_TOOLCHAIN_FILE=' + (NDK / 'build/cmake/android.toolchain.cmake').as_posix(),
                   '-DANDROID_ABI=' + abi, '-DANDROID_PLATFORM=android-24', '-DANDROID_STL=c++_static',
                   '-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=' + (OUT / 'libs' / abi).as_posix()]
    run(cmake, '-S', ANDROID, '-B', dest, '-DCMAKE_BUILD_TYPE=Release', *options)
    run(cmake, '--build', dest, '--config', 'Release', '--parallel', '6')
    if abi == 'host':
        run(cmake.with_name('ctest' + cmake.suffix), '--test-dir', dest, '-C', 'Release', '-V')


def replay():
    classes = OUT / 'classes'
    classes.mkdir(exist_ok=True)
    run('javac', '-encoding', 'UTF-8', '-cp', SDK / 'platforms/android-35/android.jar',
        '-d', classes, JAVA / 'NativeBridge.java', JAVA / 'FieldPolicy.java',
        JAVA / 'EditorSession.java', ANDROID / 'tests/Replay.java')
    library = OUT / 'host/Release' if os.name == 'nt' else OUT / 'host'
    run('java', '-Xcheck:jni', '-XX:ErrorFile=' + str(OUT / 'tmp/hs_err_pid%p.log'),
        '-Djava.library.path=' + str(library), '-cp', classes,
        'org.epocanva.ime.Replay', RESOURCES)


def apk():
    gradle = os.environ.get('GRADLE_BIN') or shutil.which('gradle')
    if not gradle:
        gradle = next((Path.home() / '.gradle/wrapper/dists/gradle-8.14-all').glob(
            '*/gradle-8.14/bin/' + ('gradle.bat' if os.name == 'nt' else 'gradle')), None)
    if not gradle:
        raise SystemExit('Set GRADLE_BIN to Gradle 8.14')
    os.environ.update(ANDROID_HOME=str(SDK), ANDROID_USER_HOME=str(OUT / 'android-home'),
                      GRADLE_USER_HOME=str(OUT / 'gradle'))
    run(gradle, '--no-daemon', '--offline', '--max-workers=4', '--console=plain',
        '--project-cache-dir', OUT / 'project-cache', '-p', ANDROID, 'assembleDebug', 'assembleDebugAndroidTest')
    artifact, = (OUT / 'app/outputs/apk/debug').glob('*.apk')
    print(artifact, 'SHA256', hashlib.sha256(artifact.read_bytes()).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('phase', choices=['all', 'host', 'replay', 'native', 'apk', *ABIS])
    phase = parser.parse_args().phase
    for directory in ('tmp', 'home', 'android-home', 'gradle'):
        (OUT / directory).mkdir(parents=True, exist_ok=True)
    os.environ.update(TEMP=str(OUT / 'tmp'), TMP=str(OUT / 'tmp'), TMPDIR=str(OUT / 'tmp'),
                      JAVA_TOOL_OPTIONS=f'-Duser.home="{OUT / "home"}" -Djava.io.tmpdir="{OUT / "tmp"}"')
    if phase in ('all', 'host'):
        build('host')
    if phase in ('all', 'replay'):
        replay()
    for abi in ABIS:
        if phase in ('all', 'native', abi):
            build(abi)
    if phase in ('all', 'apk'):
        apk()
