"""Regression checks for reporting/exit codes, isolated from product input."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


with tempfile.TemporaryDirectory() as directory:
    app = Path(directory)
    tests = app / 'tests'
    tests.mkdir()
    runner = tests / 'run_revision_checks.py'
    shutil.copyfile(Path(__file__).with_name(runner.name), runner)

    def run(group, expected, *extra):
        result = subprocess.run([sys.executable, str(runner), '--group', group, *extra],
                                capture_output=True, text=True, timeout=15)
        assert result.returncode == expected, (result.stdout, result.stderr)
        out = app / 'verification' / group
        report = json.loads((out / 'results.json').read_text(encoding='utf-8'))
        assert report['complete'] and report['sourceTreeUnchanged']
        return {r['name']: r for r in report['results']}

    (tests / 'codec_twitch_live.mjs').write_text("console.log('SKIP manual check')")
    assert run('offline', 0, '--strict-skips')['codec_twitch_live.mjs']['status'] == 'SKIP'
    (tests / 'media.py').write_text("print('SKIP: missing headers')")
    assert run('offline', 0)['media.py']['status'] == 'SKIP'
    assert run('offline', 1, '--strict-skips')['media.py']['skipReasons'] == ['SKIP: missing headers']
    (tests / 'media.py').write_text("print('SKIP partial'); raise SystemExit(2)")
    assert run('offline', 1)['media.py']['status'] == 'FAIL'
    (tests / 'known_failures.txt').write_text('media.py # synthetic reason')
    assert run('offline', 0)['media.py']['status'] == 'KNOWN'
    (tests / 'omnibox_browser.mjs').write_text("""
import fs from 'node:fs';
const out=process.env.ROOTED_TEST_OUTPUT;
fs.mkdirSync(out,{recursive:true});
fs.writeFileSync(out+'/sample',out.endsWith('.retry')?'second':'first');
console.log('diagnostic: '+out);
if(!out.endsWith('.retry'))process.exit(7);
""")
    attempt = run('browser', 1)['omnibox_browser.mjs']
    assert attempt['status'] == 'FAIL' and attempt['attemptExitCodes'] == [7, 0]
    first = app / 'verification/browser/omnibox_browser.mjs'
    assert (first / 'sample').read_text() == 'first'
    assert (first.parent / (first.name + '.retry') / 'sample').read_text() == 'second'
    assert 'diagnostic:' in (first.parent / (first.name + '.first.log')).read_text()

print('PASS: runner classifies SKIP/KNOWN/FAIL and preserves failed attempt across retry')
