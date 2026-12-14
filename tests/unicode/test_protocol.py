"""Black-box checks for the portable differential and controlled TSF runners."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def check(binary, tsf, directory):
    header = b'' if tsf else b'epocanva-unicode-v1\n'
    mutant = b'6 0 0 0\n' if tsf else b'15 0 0 0\n'
    canary = b'SYNTHETIC_NON_NUMERIC_CANARY'

    def invoke(expected, *args):
        result = subprocess.run([binary, *args], cwd=directory, capture_output=True, timeout=30)
        output = result.stdout + result.stderr
        require(canary not in output, 'input leaked to console')
        require(result.returncode == expected, f'{args[0]} expected {expected}, got {result.returncode}')
        require((b'RESULT PASS' in output) == (expected == 0), 'false pass marker')
        return output

    def report(name, mode, outcome):
        raw = (directory / name).read_bytes()
        require(canary not in raw and raw.isascii(), 'report leaked text')
        doc = json.loads(raw)
        require(doc['mode'] == mode and doc['result'] == outcome, 'incorrect classification')
        rows = doc['seeds' if tsf else 'runs']
        require(len(rows) == 1 and rows[0]['operations'] == doc['total_ops'], 'wrong inventory')
        return rows[0]

    # Equivalent decimal and hexadecimal seeds must give exactly the same bytes.
    for name, seed in [('a', '0x2a'), ('b', '42'), ('c', '43')]:
        invoke(0, '--seed', seed, '--ops', '512', '--report', name)
        row = report(name, 'custom', 'passed')
        require(row['operations'] == 512 and row['seed'] == hex(int(seed, 0)), 'wrong seed/count')
    streams = [(directory / (name + '.seed-1.replay')).read_bytes() for name in 'abc']
    require(streams[0] == streams[1] != streams[2], 'non-deterministic or ignored seed')
    require(streams[0].startswith(header) and re.fullmatch(rb'(?:\d+ \d+ \d+ \d+\n){512}',
                                                          streams[0][len(header):]), 'non-numeric payload')
    invoke(0, '--replay', 'a.seed-1.replay', '--report', 'ok')
    row = report('ok', 'replay', 'passed')
    require(row['operations'] == 512 and row['seed'] is None, 'replay invented provenance')
    for key in ('operation_counts',) if tsf else ('writes', 'rejected', 'peak_clusters'):
        require(row[key] == report('a', 'custom', 'passed')[key], 'successful replay differs')

    invalid = [('--seed',), ('--seed', '0'), ('--seed', '-2'), ('--seed', '0x'), ('--seed', '1x'),
               ('--seed', '18446744073709551616'), ('--ops', '1'), ('--seed', '1', '--ops', '0'),
               ('--seed', '1', '--ops', '100001'), ('--seed', '1', '--ops', '1', '--ops', '1'),
               ('--seed', '1', '--seed', '2'), ('--seed', '2', '--replay', 'a.seed-1.replay'),
               ('--seed', '1', '--force-fail'), ('--self-test', '--force-fail'), ('--unknown',),
               ('--report', ''), ('--report', '.'), ('--report', 'a', '--report', 'b'),
               ('--replay', ''), ('--replay', 'a.seed-1.replay', '--report', 'a.seed-1.replay'),
               ('--reduce-ms', '0'), ('--reduce-ms', '30001'), ('--reduce-attempts', '257'),
               ('--reduce-attempts', '-1'), ('--ops', '2', '--replay', 'a.seed-1.replay')]
    for args in invalid:
        invoke(2, *args)
    require((directory / 'a.seed-1.replay').read_bytes() == streams[0], 'input was overwritten')
    for payload in [b'', b'0 1 2\n', b'1 2 3 4 5\n', b'0 0 0 -1\n', b'0 1 0 4294967296\n',
                    b'0 0 0 0\0more\n', b'16 0 0 0\n', b'1' * 4096, canary,
                    b'0 0 0 0\n' * 100001]:
        (directory / 'bad').write_bytes(header + payload)
        invoke(2, '--replay', 'bad', '--report', 'rejected')
        require(canary not in (directory / 'rejected').read_bytes(), 'malformed input leaked')

    invoke(1, '--force-fail', '--report', 'mutation')
    failure = report('mutation', 'negative-control', 'failed')
    require(failure['mismatch'] == 'document', 'omitted write went undetected')
    original = 'mutation.original.replay' if tsf else 'mutation.seed-1.replay'
    minimal = 'mutation.reduced.replay'
    require(not failure['exhausted'] and failure['retained'] == 1, 'missing completed reduction')
    fixture = Path(__file__).with_name('tsf-omitted-write.replay' if tsf else 'omitted-write.replay')
    require((directory / minimal).read_bytes() == fixture.read_bytes() == header + mutant,
            'unexpected minimum')
    require((directory / original).read_bytes().endswith(mutant), 'missing original failure')
    for replay in (original, minimal, minimal):
        invoke(1, '--replay', replay, '--report', 'again')
        require(report('again', 'replay', 'failed')['mismatch'] == 'document', 'failure changed')
        require((directory / 'again.reduced.replay').read_bytes() == header + mutant, 'unstable minimum')
    (directory / 'fixed').write_bytes(header + b'0 0 0 0\n')
    invoke(0, '--replay', 'fixed')
    # Reuse the same output name. An earlier complete reduction must never
    # appear to certify the newly budget-limited sample.
    output = invoke(1, '--replay', original, '--report', 'again', '--reduce-attempts', '1')
    limited = report('again', 'replay', 'failed')
    if tsf:
        require(b'budget-exhausted attempts=1' in output, 'missing exhausted marker')
    require(limited['exhausted'] and limited['attempts'] == 1, 'ignored trial limit')
    require(not (directory / 'again.minimal.replay').exists(), 'false minimality claim')
    retained = (directory / 'again.reduced.replay').read_bytes()[len(header):].splitlines()
    require(len(retained) == limited['retained'] > 1, 'mismatched retained count')
    invoke(1, '--replay', 'again.reduced.replay')
    print(f'custom=512 invalid={len(invalid)} malformed=10 omitted-write={failure["operations"]}->1 '
          'reproduced twice, limited to one trial')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('--tsf', action='store_true')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
        check(args.binary.resolve(), args.tsf, Path(tmp))
