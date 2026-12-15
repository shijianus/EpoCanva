"""Check the authored evaluation set without importing or querying the backend."""
from collections import Counter
from pathlib import Path
import unicodedata


def fold(text):
    return ''.join(c for c in unicodedata.normalize('NFD', text.casefold())
                   if not unicodedata.combining(c))


def edits(a, b):
    # OSA on ASCII projections, one UTF-8 byte per column. No keyboard weights.
    cells = [list(range(len(b) + 1))]
    for i, first in enumerate(a, 1):
        row = [i]
        for j, second in enumerate(b, 1):
            value = min(cells[-1][j] + 1, row[-1] + 1,
                        cells[-1][j - 1] + (first != second))
            if i > 1 and j > 1 and a[i - 2] == second and b[j - 2] == first:
                value = min(value, cells[-2][j - 2] + 1)
            row.append(value)
        cells.append(row)
    return cells[-1][-1]


def rows(name):
    for number, line in enumerate(Path(__file__).with_name(name).read_bytes().decode().splitlines(), 1):
        tag, group, typed, target = line.split('\t')
        yield number, tag, group, typed, target


def main():
    prior = {(tag, fold(text)) for file in ('cases.tsv', 'holdout.txt')
             for _, tag, _, typed, target in rows(file) for text in (typed, target)}
    errors = []
    groups = Counter()
    for number, tag, group, typed, target in rows('independent.txt'):
        a, b = fold(typed), fold(target)
        if ((tag, a) in prior or (tag, b) in prior or typed == target or
                not a.isascii() or not b.isascii() or not a.isalpha() or not b.isalpha()):
            errors.append(f'row {number}: duplicate or invalid pair')
        prior.update(((tag, a), (tag, b)))
        if group in ('single', 'double'):
            distance = edits(a, b)
            if distance != (1 if group == 'single' else 2):
                errors.append(f'row {number}: {distance} edits')
        elif group == 'prefix':
            if not b.startswith(a) or len(a) >= len(b):
                errors.append(f'row {number}: invalid prefix')
        elif group in ('case', 'accent') and a != b:
            errors.append(f'row {number}: invalid folded key')
        groups[tag, group] += 1
    expected = {'prefix': 8, 'single': 10, 'double': 10, 'accent': 8, 'case': 4}
    if groups != {(tag, category): n for tag in ('es-ES', 'de-DE') for category, n in expected.items()}:
        errors.append('invalid category distribution')
    if errors:
        raise SystemExit('\n'.join(errors))
    print('80 new input/target pairs, disjoint folded keys, checked independent of resources')


if __name__ == '__main__':
    main()
