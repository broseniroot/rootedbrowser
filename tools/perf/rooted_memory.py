"""Sample an existing, isolated Windows ROOTED process tree. Never launch or alter it."""
import argparse
import ctypes as c
import json
from pathlib import Path
import statistics
import sys
import time


class Counters(c.Structure):
    """PROCESS_MEMORY_COUNTERS_EX2, x64 psapi.h."""
    _fields_ = [('cb', c.c_uint32), ('PageFaultCount', c.c_uint32)] + [
        (name, c.c_size_t) for name in (
            'PeakWorkingSetSize', 'WorkingSetSize', 'QuotaPeakPagedPoolUsage',
            'QuotaPagedPoolUsage', 'QuotaPeakNonPagedPoolUsage',
            'QuotaNonPagedPoolUsage', 'PagefileUsage', 'PeakPagefileUsage',
            'PrivateUsage', 'PrivateWorkingSetSize')
    ] + [('SharedCommitUsage', c.c_uint64)]


def windows_counters():
    if sys.platform != 'win32' or c.sizeof(c.c_void_p) != 8:
        raise SystemExit('Requires 64-bit Windows and Python; see MEMORY.md')
    dll = c.WinDLL('kernel32', use_last_error=True)
    open_process = dll.OpenProcess
    open_process.argtypes = (c.c_uint32, c.c_int, c.c_uint32)
    open_process.restype = c.c_void_p
    close = dll.CloseHandle
    close.argtypes = (c.c_void_p,)
    memory = dll.K32GetProcessMemoryInfo
    memory.argtypes = (c.c_void_p, c.POINTER(Counters), c.c_uint32)
    sentinel = (1 << 64) - 1

    def read(pid):
        handle = open_process(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
        if not handle:
            raise c.WinError(c.get_last_error())
        try:
            value = Counters(cb=c.sizeof(Counters), PrivateWorkingSetSize=sentinel)
            if not memory(handle, c.byref(value), c.sizeof(value)):
                raise c.WinError(c.get_last_error())
            if value.PrivateWorkingSetSize == sentinel or value.cb < c.sizeof(value):
                raise RuntimeError('Private WS unavailable: update Windows (EX2 required)')
            return value.PrivateUsage, value.PrivateWorkingSetSize
        finally:
            close(handle)
    return read


def classify(proc, root):
    name = proc.name().lower()
    if name == 'rooted_codec_host.exe':
        return 'codec_host'
    if name != 'rooted.exe':
        return 'other'
    for arg in proc.cmdline()[1:]:
        if arg.startswith('--type='):
            kind = arg.partition('=')[2]
            return {'gpu-process': 'gpu', 'renderer': 'renderer',
                    'utility': 'utility'}.get(kind, 'other')
    return 'browser' if proc == root else 'other'


def snapshot(root, previous, read, process_errors):
    # psutil.Process identities include creation time. Keep observed descendants
    # whose intermediate parent exited, but never follow reused PIDs.
    if not root.is_running():
        raise RuntimeError('ROOTED exited before the requested end')
    found = {root, *root.children(recursive=True)}
    for proc in previous.keys() - found:
        if proc.is_running():
            found.add(proc)
            found.update(proc.children(recursive=True))
    current, rows, errors = {}, [], []
    for proc in sorted(found, key=lambda p: p.pid):
        try:
            role = previous.get(proc) or classify(proc, root)
            private, pws = read(proc.pid)
            cpu = proc.cpu_times()
            if not proc.is_running():
                raise ProcessLookupError
            current[proc] = role
            rows.append(dict(pid=proc.pid, born=proc.create_time(), role=role,
                             private_B=private, private_ws_B=pws, cpu_s=cpu.user + cpu.system))
        except process_errors as error:
            errors.append(dict(pid=proc.pid, reason=type(error).__name__))
    return current, rows, errors


def collect(args):
    read = windows_counters()
    import psutil  # optional measurement tool only, not a product dependency
    root = psutil.Process(args.pid)
    if classify(root, root) != 'browser':
        raise SystemExit('Select the parent rooted.exe PID, not a CEF child')
    read(root.pid)  # fail before creating output on unsupported systems
    previous = {}
    incomplete = False
    with args.file.open('x', encoding='utf8') as out:
        start = time.perf_counter()
        for i in range(args.seconds):
            wait = start + i - time.perf_counter()
            if wait > 0:
                time.sleep(wait)
            t = time.perf_counter()
            utc = time.time()
            previous, rows, errors = snapshot(root, previous, read, (psutil.Error, OSError))
            sample = dict(second=i, elapsed=t-start, utc=utc, rows=rows, errors=errors,
                          duration_ms=1000*(time.perf_counter()-t))
            print(json.dumps(sample, allow_nan=False), file=out, flush=True)
            if errors or sample['duration_ms'] >= 1000 or abs(t-start-i) >= .5:
                incomplete = True
                print('Incomplete or late sample:', i, errors, file=sys.stderr)
    if incomplete:
        raise SystemExit(1)


def summarize(samples, windows):
    if not samples:
        raise ValueError('No samples')
    lifetimes, last, invalid = {}, set(), []
    for i, sample in enumerate(samples):
        if sample['second'] != i or (i and sample['elapsed'] <= samples[i-1]['elapsed']):
            raise ValueError('Expected an ordered, uninterrupted sample sequence')
        now = set()
        browsers = 0
        for row in sample['rows']:
            key = (row['pid'], row['born'])
            if key in now:
                raise ValueError('Duplicate process identity')
            now.add(key)
            browsers += row['role'] == 'browser'
            lifetime = lifetimes.setdefault(key, dict(pid=key[0], born=key[1],
                role=row['role'], first_seen_s=sample['elapsed'], absent_since_s=None))
            lifetime['absent_since_s'] = None
        for key in last - now:
            lifetimes[key]['absent_since_s'] = sample['elapsed']
        last = now
        if (sample['errors'] or browsers != 1 or sample['duration_ms'] >= 1000
                or abs(sample['elapsed']-i) >= .5):
            invalid.append(i)
    result = {'invalid_seconds': invalid, 'processes': list(lifetimes.values()), 'windows': {}}
    roles = ['all', 'browser', 'renderer', 'gpu', 'utility', 'codec_host', 'other']
    for name, begin, end in windows:
        if not 0 <= begin < end <= len(samples) or name in result['windows']:
            raise ValueError('Unknown, repeated or truncated window: ' + name)
        if any(begin <= i < end for i in invalid):
            result['windows'][name] = {'incomplete': True}
            continue
        periods = samples[begin:end]
        output = result['windows'][name] = {}
        times = [s['elapsed'] for s in periods]
        for role in roles:
            groups = [[r for r in s['rows'] if role == 'all' or r['role'] == role]
                      for s in periods]
            counts = list(map(len, groups))
            stats = output[role] = dict(n=len(groups), count_min=min(counts),
                                       count_max=max(counts), count_end=counts[-1])
            for field in ('private_B', 'private_ws_B'):
                values = [sum(r[field] for r in group) for group in groups]
                slope = statistics.linear_regression(times, values).slope if len(values) > 1 else None
                stats[field] = dict(median=statistics.median(values), peak=max(values),
                    last=values[-1], MB_per_min=slope*60/1e6 if slope is not None else None)
    return result


def window(value):
    try:
        name, start, stop = value.split(':')
        return name, int(start), int(stop)
    except ValueError as e:
        raise argparse.ArgumentTypeError('Use name:start_s:end_s') from e


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    cmds = parser.add_subparsers(dest='mode', required=True)
    live = cmds.add_parser('collect')
    live.add_argument('pid', type=int)
    live.add_argument('seconds', type=int)
    live.add_argument('file', type=Path)
    report = cmds.add_parser('report')
    report.add_argument('file', type=Path)
    report.add_argument('window', nargs='+', type=window)
    args = parser.parse_args()
    if args.mode == 'collect':
        if args.seconds <= 0 or args.pid <= 0:
            parser.error('Positive seconds and PID required')
        collect(args)
    else:
        with args.file.open(encoding='utf8') as f:
            summary = summarize([json.loads(line) for line in f], args.window)
        print(json.dumps(summary, indent=2, allow_nan=False))
        if summary['invalid_seconds']:
            raise SystemExit(1)


if __name__ == '__main__':
    main()
