"""Consistency check for the KERN concept docs. Not product code.

    python docs/tools/check_docs.py          (from anywhere; finds the repo root itself)

Checks every Markdown file under docs/ and spikes/, plus the root README.md, INSTALL.md, INSTALL-SHELL.md and CLAUDE.md:
- relative links point to files that exist, and #anchors to headings that exist (GitHub's slug rules);
- ASSUMPTIONS.md: ids sorted within "Open", "Settled" and "Withdrawn";
- every [A##] cited in a bracket exists under "Open" (a settled or withdrawn id must be cited by its source);
- every open assumption is cited somewhere;
- every [V:S#] names a source in docs/concept/README.md's table.
Exit status 1 if anything is wrong.
"""
import glob
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


def slug(heading):
    h = heading.strip().lower()
    h = re.sub(r'[^\w\- ]', '', h)
    return h.replace(' ', '-')


def read(p):
    with open(p, encoding='utf-8') as f:
        return f.read()


def main():
    docs = sorted(set(
        glob.glob(os.path.join(ROOT, 'docs', '**', '*.md'), recursive=True)
        + glob.glob(os.path.join(ROOT, 'spikes', '**', '*.md'), recursive=True)
        + [p for p in (os.path.join(ROOT, 'README.md'), os.path.join(ROOT, 'CLAUDE.md'), os.path.join(ROOT, 'INSTALL.md'), os.path.join(ROOT, 'INSTALL-SHELL.md')) if os.path.exists(p)]))
    rel = lambda p: os.path.relpath(p, ROOT)
    anchors = {}
    for p in docs:
        anchors[os.path.normpath(p)] = {slug(m.group(1)) for m in re.finditer(r'^#{1,6} (.*)$', read(p), re.M)}
    bad = 0
    for p in docs:
        for m in re.finditer(r'\]\(([^)\s]+)\)', read(p)):
            target = m.group(1)
            if re.match(r'[a-z]+:', target):
                continue
            path, _, frag = target.partition('#')
            tp = os.path.normpath(os.path.join(os.path.dirname(p), path)) if path else os.path.normpath(p)
            if not os.path.exists(tp):
                print('MISSING  ', rel(p), target)
                bad += 1
            elif frag and tp.endswith('.md') and frag not in anchors.get(tp, set()):
                print('ANCHOR   ', rel(p), target)
                bad += 1

    a = read(os.path.join(ROOT, 'docs', 'concept', 'ASSUMPTIONS.md'))
    part = lambda start, end: a.split(start)[1].split(end)[0] if end else a.split(start)[1]
    ids = lambda s: re.findall(r'^\| (A\d{2,3}) \|', s, re.M)
    op, se, wd = ids(part('## Open', '## Settled')), ids(part('## Settled', '## Withdrawn')), ids(part('## Withdrawn', None))
    for name, lst in (('open', op), ('settled', se), ('withdrawn', wd)):
        if lst != sorted(lst, key=lambda x: int(x[1:])):
            print('UNSORTED ', name)
            bad += 1
    print('assumptions: %d open, %d settled, %d withdrawn' % (len(op), len(se), len(wd)))

    cited = {}
    for p in docs:
        if p.endswith('ASSUMPTIONS.md'):
            continue
        for m in re.finditer(r'\[([^\]]*)\]', read(p)):
            for n in re.findall(r'\bA(\d{2,3})\b', m.group(1)):
                cited.setdefault('A' + n, set()).add(rel(p))
    for aid, files in sorted(cited.items()):
        kind = 'SETTLED  ' if aid in se else 'WITHDRAWN' if aid in wd else None if aid in op else 'UNKNOWN  '
        if kind:
            print(kind, aid, 'cited in', ', '.join(sorted(files)))
            bad += 1
    uncited = [x for x in op if x not in cited]
    if uncited:
        print('UNCITED  ', ' '.join(uncited))
        bad += 1

    sources = set(re.findall(r'^\| (S\d+) \|', read(os.path.join(ROOT, 'docs', 'concept', 'README.md')), re.M))
    for p in docs:
        for s in sorted(set(re.findall(r'V:(S\d+)', read(p)))):
            if s not in sources:
                print('NOSOURCE ', s, rel(p))
                bad += 1
    print('problems: %d' % bad)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
