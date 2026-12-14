"""Check local default runs without changing or invoking release acceptance."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/product'))
import verify_stress_reference_model as editor


def verify(build):
    total = len(editor.SEEDS) * editor.SEED_OPERATIONS
    editor.require(total == 500_000 and len(editor.SEEDS) == 5, 'unexpected acceptance profile')
    report = build / 'tests/editor_reference_model/editor-report.json'
    rows = editor.measurement(report, 'stress', total, 0, 'passed')
    editor.require([r['seed'] for r in rows] == list(editor.SEEDS), 'editor seeds changed')
    for ordinal, row in enumerate(rows, 1):
        stream = Path(f'{report}.seed-{ordinal}.replay')
        expected, counts = editor.seeded_replay(row['seed'], editor.SEED_OPERATIONS)
        editor.require(stream.stat().st_size == len(expected) and stream.read_bytes() == expected,
                       'editor replay differs from fixed seed')
        editor.verify_row(row, editor.SEED_OPERATIONS, counts, '')
        samples = row['resource_samples']
        print(row['seed'], hashlib.sha256(expected).hexdigest(),
              f"handles={samples[0]['handles']}->{samples[-1]['handles']}")
    # Use the existing sampling/teardown checks over local measurements. This
    # does not certify the separate resource bundle required by the release gate.
    editor.verify_resources(rows, {'format': 'epocanva-editor-stress-resources-v1', 'seeds': [
        {'seed': row['seed'], 'samples': row['resource_samples']} for row in rows]})
    assessment = editor.resource_assessment(ROOT, rows)
    print('TSF', total, assessment['metrics'])
    editor.require(assessment['status'] == 'passed', 'resource thresholds exceeded')

    portable = json.loads((build / 'tests/unicode/differential.json').read_bytes())
    runs = portable['runs']
    editor.require(portable['mode'] == 'unicode-differential' and portable['result'] == 'passed'
                   and portable['total_ops'] == total and [r['seed'] for r in runs] == list(editor.SEEDS),
                   'expected full Unicode differential run')
    for run in runs:
        editor.require(run['operations'] == editor.SEED_OPERATIONS and run['mismatch'] == ''
                       and run['writes'] > 0 and run['rejected'] > 0 and 0 < run['peak_clusters'] <= 256
                       and run['writes'] + run['rejected'] < run['operations'], 'invalid differential coverage')
    print('Unicode differential', total, 'writes', sum(r['writes'] for r in runs),
          'rejected', sum(r['rejected'] for r in runs), 'peak clusters', max(r['peak_clusters'] for r in runs))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    verify(parser.parse_args().build)
