import unittest

from rooted_frames import actions, cadence, chromium, osr


class FrameTests(unittest.TestCase):
    def test_actions(self):
        rows = [dict(action_id=str(i), kind='hover', start_ms='0', begin_ms='1',
                     paint_ms='1', submit_ms='1', present_ms=str(i)) for i in range(1, 201)]
        stats = actions(rows)['hover']
        self.assertEqual(stats['latency_ms']['p95'], 190)
        self.assertEqual(stats['latency_ms']['p99'], 198)
        self.assertEqual(stats['submit_to_present_ms']['p50'], 99)
        self.assertFalse(stats['under_200'])
        self.assertTrue(actions(rows[:-1])['hover']['under_200'])
        with self.assertRaises(ValueError):
            actions(rows + [rows[0]])
        with self.assertRaises(ValueError):
            actions([dict(rows[0], begin_ms=2)])
        with self.assertRaises(ValueError):
            actions([dict(rows[0], present_ms='NaN')])
        with self.assertRaises(ValueError):
            actions([dict(rows[0], present_ms='')])

    def test_startups(self):
        rows = [dict(action_id='a', kind='startup', start_ms='42', present_ms='116')]
        self.assertEqual(actions(rows)['startup']['all_ms'], [74])

    def test_active_slots(self):
        rows = [dict(segment='open', vsync=i, content_id=frame, copy_B='40')
                for i, frame in enumerate(['a', '', 'a', 'b'])]
        result = cadence(rows, 120)
        self.assertEqual(result['missed_share'], .25)
        self.assertEqual(result['repeat_content'], 1)
        self.assertEqual(result['copy_B'], 160)
        self.assertAlmostEqual(result['budget_ms'], 8.33333, 4)
        rows[-1]['copy_B'] = ''
        self.assertIsNone(cadence(rows, 60)['copy_B'])
        with self.assertRaises(ValueError):
            cadence(rows[0:1]+rows[2:], 60)

    def test_diagnostic_allowlist(self):
        prefix = '2026-10-14 19:02:01.200 popup menu: '
        result = osr([prefix+'unknown content', prefix+'paint 322x444',
                      prefix+'no fresh paint in 150 ms', prefix+'STALL: no paint'])
        self.assertEqual(result['events_logged']['popup menu'],
                         {'paint': 1, 'no fresh paint in 150': 1, 'STALL:': 1})
        with self.assertRaises(ValueError):
            osr(['no structured data'])

    def test_chrome_task_and_thread(self):
        mark = dict(pid=1, tid=1, cat='blink.user_timing')
        task = dict(name='ThreadControllerImpl::RunTask', ts=10, dur=50000, pid=1, tid=1, ph='X')
        rows = [dict(mark, name='rr-start', ts=1), task, dict(task, ts=50100, dur=50001),
                dict(task, tid=2), dict(task, ts=0), dict(mark, name='rr-end', ts=120000)]
        result = chromium({'traceEvents': rows})
        self.assertEqual(result['tasks_ms']['n'], 2)
        self.assertEqual(result['tasks_over_50_ms'], 1)
        with self.assertRaises(ValueError):
            chromium({'traceEvents': rows, 'dataLossOccurred': True})
        with self.assertRaises(ValueError):
            chromium(rows[:-1])


if __name__ == '__main__':
    unittest.main()
