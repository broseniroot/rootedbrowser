"""Summaries for renderer, OSR diagnostics and externally correlated Windows traces."""
import argparse
import collections
import csv
import json
import math
from pathlib import Path
import re


def distribution(values):
    if not values:
        return {'n': 0}
    ordered = sorted(values)
    n = len(ordered)
    result = {'n': n, 'max': ordered[-1]}
    for p in (50, 95, 99):
        result['p'+str(p)] = ordered[math.ceil(p*n/100)-1]
    return result


def ms(value):
    number = float(value)
    if not math.isfinite(number) or number < 0:
        raise ValueError('Expected finite, nonnegative milliseconds')
    return number


def chromium(data):
    """One renderer thread bounded by two User Timing marks in Chrome trace JSON."""
    if isinstance(data, dict) and data.get('dataLossOccurred'):
        raise ValueError('Chrome reported trace loss')
    events = data if isinstance(data, list) else data['traceEvents']
    bounds = []
    for name in ('rr-start', 'rr-end'):
        matches = [e for e in events if e.get('name') == name and 'blink.user_timing' in e.get('cat', '')]
        if len(matches) != 1:
            raise ValueError('Expected a single ' + name + ' mark')
        bounds.append(matches[0])
    start, stop = bounds
    tid = (start['pid'], start['tid'])
    if (stop['pid'], stop['tid']) != tid or start['ts'] >= stop['ts']:
        raise ValueError('Mismatched renderer or inverted marks')
    times = {k: [] for k in ('RunTask', 'ThreadControllerImpl::RunTask', 'Paint', 'Layout', 'UpdateLayoutTree')}
    for e in events:
        name = e.get('name')
        if name not in times or e.get('ph') != 'X' or (e['pid'], e['tid']) != tid:
            continue
        if start['ts'] <= e['ts'] < stop['ts']:
            times[name].append(ms(e['dur'])/1000)
    if times['RunTask'] and times['ThreadControllerImpl::RunTask']:
        raise ValueError('Ambiguous task streams; select one before analysis')
    tasks = times.pop('RunTask') or times['ThreadControllerImpl::RunTask']
    times.pop('ThreadControllerImpl::RunTask')
    if not tasks:
        raise ValueError('No complete renderer task stream')
    return {'interval_ms': (stop['ts']-start['ts'])/1000,
            'tasks_ms': distribution(tasks), 'tasks_over_50_ms': sum(t > 50 for t in tasks),
            **{name+'_ms': distribution(values) for name, values in times.items()}}


def actions(rows):
    """Only join events that have already been matched to a useful present."""
    names = ('start_ms', 'begin_ms', 'paint_ms', 'compose_ms', 'submit_ms', 'present_ms')
    seen = set()
    groups = collections.defaultdict(lambda: collections.defaultdict(list))
    for row in rows:
        key = row['action_id']
        kind = row['kind']
        if not key or key in seen or not re.fullmatch('[a-z_]+', kind):
            raise ValueError('Invalid kind, duplicate or missing action')
        seen.add(key)
        if not row[names[0]] or not row[names[-1]]:
            raise ValueError('Action has no matched presentation')
        stamps = [(n[:-3], ms(row[n])) for n in names if row.get(n)]
        if any(x[1] > y[1] for x, y in zip(stamps, stamps[1:])):
            raise ValueError('Inverted timestamps')
        groups[kind]['latency_ms'].append(stamps[-1][1]-stamps[0][1])
        if len(stamps) > 2:
            for (a, x), (b, y) in zip(stamps, stamps[1:]):
                groups[kind][a+'_to_'+b+'_ms'].append(y-x)
    if not seen:
        raise ValueError('No actions')
    return {kind: {**{k: distribution(v) for k, v in sections.items()},
                   **({'all_ms': sections['latency_ms']} if kind == 'startup' else
                      {'under_200': len(sections['latency_ms']) < 200})}
            for kind, sections in groups.items()}


def cadence(rows, hz):
    """One row per expected active vblank, with blanks for confirmed misses."""
    if not math.isfinite(hz) or hz <= 0:
        raise ValueError('Expected positive refresh rate')
    last = {}
    n = misses = repeated = copies = known = 0
    for row in rows:
        segment, index = row['segment'], int(row['vsync'])
        if not segment or index < 0 or (segment in last and index != last[segment][0]+1):
            raise ValueError('Incomplete vblank sequence')
        prior = last.get(segment, (None, None))[1]
        frame = row['content_id']
        n += 1
        if not frame:
            misses += 1
        elif frame == prior:
            repeated += 1
        last[segment] = (index, frame or prior)
        if row.get('copy_B'):
            size = int(row['copy_B'])
            if size < 0:
                raise ValueError('Negative byte count')
            copies += size
            known += 1
    if not n:
        raise ValueError('No active slots')
    return dict(budget_ms=1000/hz, active_slots=n, missed=misses, missed_share=misses/n,
                repeat_content=repeated, copy_B=copies if known == n else None,
                slots_with_copy_count=known)


def osr(lines):
    # Tight allowlist; do not echo arbitrary text from the diagnostic file.
    pattern = re.compile(r'^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} '
                         r'(popup (?:menu|downloads|shields|confirm)|session): (.*)$')
    tags = ('open requested', 'at rest', 'frames on', 'frames off', 'window show',
            'window hide', 'press hit=', 'no paint after 8', 'STALL:', 'STALL persists',
            'no fresh paint in 150', 'no frame in 1 s', 'renderer UNRESPONSIVE',
            'renderer TERMINATED', 'paint came after', 'paint ')
    counts = collections.defaultdict(collections.Counter)
    for line in lines:
        match = pattern.match(line)
        if not match:
            continue
        surface, message = match.groups()
        for tag in tags:
            if message.startswith(tag):
                counts[surface][tag.strip()] += 1
                break
    if not counts:
        raise ValueError('No recognized millisecond diagnostics')
    return {'diagnostics_only': True, 'events_logged': counts}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=['chromium', 'osr', 'actions', 'cadence'])
    parser.add_argument('file', type=Path)
    parser.add_argument('--hz', type=float)
    args = parser.parse_args()
    with args.file.open(encoding='utf-8-sig', newline='') as f:
        if args.mode == 'osr':
            result = osr(f)
        elif args.mode == 'chromium':
            result = chromium(json.load(f))
        elif args.mode == 'actions':
            result = actions(csv.DictReader(f))
        else:
            if args.hz is None:
                parser.error('cadence requires --hz')
            result = cadence(csv.DictReader(f), args.hz)
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
