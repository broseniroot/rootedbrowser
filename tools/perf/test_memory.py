import ctypes
import unittest

from rooted_memory import Counters, classify, snapshot, summarize


class Proc:
    def __init__(self, pid, kind=None, exe='rooted.exe', born=1000):
        self.pid, self.kind, self.exe, self.born = pid, kind, exe, born
        self.live = True
        self.descendants = set()

    def name(self):
        return self.exe

    def cmdline(self):
        return [self.exe, '--type='+self.kind] if self.kind else [self.exe]

    def children(self, recursive):
        assert recursive
        return self.descendants

    def create_time(self):
        return self.born

    def cpu_times(self):
        return type('Times', (), {'user': 0.5, 'system': 1})

    def is_running(self):
        return self.live


class MemoryTest(unittest.TestCase):
    def test_windows_x64_layout(self):
        self.assertEqual(ctypes.sizeof(Counters), 96)
        self.assertEqual(Counters.PrivateUsage.offset, 72)
        self.assertEqual(Counters.PrivateWorkingSetSize.offset, 80)

    def test_classification(self):
        root = Proc(1)
        self.assertEqual(classify(root, root), 'browser')
        self.assertEqual(classify(Proc(2, 'gpu-process'), root), 'gpu')
        self.assertEqual(classify(Proc(3, 'utility'), root), 'utility')
        self.assertEqual(classify(Proc(4, 'renderer'), root), 'renderer')
        self.assertEqual(classify(Proc(5, exe='ROOTED_CODEC_HOST.EXE'), root), 'codec_host')
        self.assertEqual(classify(Proc(6, exe='helper.exe'), root), 'other')

    def test_tree(self):
        root, renderer, child = Proc(1), Proc(2, 'renderer'), Proc(3, 'utility')
        root.descendants = {renderer, child}
        prev, samples = {}, []
        for i in range(3):
            if i == 1:
                renderer.live = False
                root.descendants = set()  # child still alive after its parent exited
            if i == 2:
                root.descendants.add(Proc(2, 'renderer', born=2000))
            prev, rows, errors = snapshot(root, prev, lambda pid: (pid * 10**6, pid), OSError)
            samples.append(dict(second=i, elapsed=i, rows=rows, errors=errors, duration_ms=1))
        summary = summarize(samples, [('all_time', 0, 3), ('tail', 1, 3)])
        self.assertEqual(len(summary['processes']), 4)
        self.assertEqual(summary['processes'][1]['absent_since_s'], 1)
        all_time = summary['windows']['all_time']
        self.assertEqual(all_time['utility']['count_min'], 1)
        self.assertEqual(all_time['renderer']['count_min'], 0)
        self.assertEqual(all_time['all']['private_B']['median'], 6_000_000)
        self.assertEqual(all_time['all']['private_ws_B']['peak'], 6)
        self.assertEqual(summary['windows']['tail']['all']['private_B']['MB_per_min'], 120)
        with self.assertRaises(ValueError):
            summarize(samples, [('too_long', 0, 4)])
        with self.assertRaises(ValueError):
            summarize(samples[1:], [('gap', 0, 2)])

    def test_incomplete(self):
        root = Proc(1)
        root.descendants.add(Proc(2, 'renderer'))

        def counter(pid):
            if pid != 1:
                raise PermissionError
            return 400, 200

        _, rows, errors = snapshot(root, {}, counter, OSError)
        samples = [dict(second=0, elapsed=0, rows=rows, errors=errors, duration_ms=1)]
        summary = summarize(samples, [('first', 0, 1)])
        self.assertEqual(summary['invalid_seconds'], [0])
        self.assertEqual(summary['windows']['first'], {'incomplete': True})
        root.live = False
        with self.assertRaises(RuntimeError):
            snapshot(root, {}, counter, OSError)


if __name__ == '__main__':
    unittest.main()
