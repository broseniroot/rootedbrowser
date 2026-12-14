#!/usr/bin/env python3
"""Run repeatable local checks. Does not build Windows/CEF or contact real accounts.
Usage: python tests/run_revision_checks.py --group offline|browser|syntax
Browser tests need Playwright and Chromium; PLAYWRIGHT_MODULE can point to its index.mjs.
"""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def source_fingerprint():
    """Hash app inputs, excluding test evidence, installed dependencies and caches."""
    digest = hashlib.sha256()
    count = 0
    for folder, dirs, files in os.walk(ROOT):
        dirs[:] = sorted(d for d in dirs if d not in {
            'verification', 'node_modules', '__pycache__', '.git', '.pytest_cache', 'build'
        })
        for name in sorted(files):
            if name.endswith(('.pyc', '.pyo')):
                continue
            path = Path(folder) / name
            relative = path.relative_to(ROOT).as_posix().encode('utf-8')
            content = path.read_bytes()
            digest.update(len(relative).to_bytes(8, 'big'))
            digest.update(relative)
            digest.update(len(content).to_bytes(8, 'big'))
            digest.update(content)
            count += 1
    return digest.hexdigest(), count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--group', choices=['offline', 'browser', 'syntax'], required=True)
    parser.add_argument('--strict-skips', action='store_true',
                        help='Fail on missing dependencies, except the manual live Twitch check')
    args = parser.parse_args()
    out = ROOT / 'verification' / args.group
    out.mkdir(parents=True, exist_ok=True)
    checkpoint_path = ROOT.parent / 'CHECKPOINT.json'
    checkpoint = json.loads(checkpoint_path.read_text(encoding='utf-8')) if checkpoint_path.exists() else {}
    fingerprint, file_count = source_fingerprint()
    commands = []
    if args.group == 'offline':
        for file in sorted((ROOT / 'tests').glob('*.py')):
            if file.name == Path(__file__).name:
                continue
            commands.append((file.name, [sys.executable, str(file)]))
        for file in sorted((ROOT / 'tests').glob('*.mjs')):
            if file.name.endswith('_browser.mjs') or file.name == 'phase6_visual_qa.mjs':
                continue
            commands.append((file.name, ['node', str(file)]))
    elif args.group == 'browser':
        commands = [(file.name, ['node', str(file)]) for file in sorted((ROOT / 'tests').glob('*_browser.mjs'))]
        commands.append(('phase6_visual_qa.mjs', ['node', str(ROOT / 'tests/phase6_visual_qa.mjs')]))
    else:
        for folder in ['ui-source', 'ui', 'transfer-extension']:
            commands.extend((folder + '-' + file.name, ['node', '--check', str(file)])
                            for file in sorted((ROOT / folder).glob('*.js')))
    if not commands:
        raise RuntimeError('No tests discovered')
    # Documented legacy failures still run and are reported, but only a NEW
    # failure fails the group (see tests/known_failures.txt).
    known = {}
    known_path = ROOT / 'tests' / 'known_failures.txt'
    if known_path.exists():
        for line in known_path.read_text(encoding='utf-8').splitlines():
            name, _, reason = line.partition('#')
            if name.strip():
                known[name.strip()] = reason.strip()
    results = []
    report = {
        'group': args.group,
        'inputCheckpoint': checkpoint.get('checkpoint'),
        'sourceTreeSha256': fingerprint,
        'sourceFileCount': file_count,
        'sourceHashScope': 'app/ excluding verification, dependencies, caches and build/',
        'nativeWindowsBuildPerformed': False,
        'realProfileOrProviderTestPerformed': False,
        'complete': False,
        'results': results,
    }

    def save_report():
        report['timestampUtc'] = datetime.datetime.now(datetime.timezone.utc).isoformat()
        for label, field in [('PASS', 'passedCommands'), ('SKIP', 'skippedCommands'),
                             ('KNOWN', 'knownFailures'), ('FAIL', 'failedCommands')]:
            report[field] = sum(row['status'] == label for row in results)
        report['totalCommands'] = len(commands)
        (out / 'results.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')

    save_report()
    def run_one(name, command, *, retry=False):
        env = os.environ.copy()
        env['ROOTED_TEST_OUTPUT'] = str(out / (name + '.retry' if retry else name))
        try:
            completed = subprocess.run(command, cwd=ROOT, env=env, capture_output=True,
                                       text=True, encoding='utf-8', errors='replace', timeout=90)
            return completed.returncode, completed.stdout + completed.stderr
        except subprocess.TimeoutExpired as error:
            def decode(value):
                return value.decode('utf-8', errors='replace') if isinstance(value, bytes) else (value or '')
            return 124, 'TIMEOUT after 90 seconds\n' + decode(error.stdout) + decode(error.stderr)
        except OSError as error:
            return 127, str(error) + '\n'

    for name, command in commands:
        start = time.monotonic()
        code, log = run_one(name, command)
        attempts = [code]
        # Historical pointer timeout: a diagnostic rerun cannot clear a failure.
        if code != 0 and name == 'omnibox_browser.mjs':
            # Never let a successful retry overwrite first-run traces or diagnostics.
            (out / (name + '.first.log')).write_text(log, encoding='utf-8')
            retry_code, retry_log = run_one(name, command, retry=True)
            attempts.append(retry_code)
            log += '\n--- diagnostic retry; first exit code retained ---\n' + retry_log
        (out / (name + '.log')).write_text(log, encoding='utf-8')
        base = name.split('-', 1)[1] if args.group == 'syntax' and '-' in name else name
        known_failure = code != 0 and base in known
        # Media checks may skip part of a suite and still exit zero. Never
        # report those as passes, and never let a SKIP line mask a nonzero exit.
        skipped = [line for line in log.splitlines() if line.startswith(('SKIP:', 'SKIP '))]
        label = ('KNOWN' if known_failure else 'FAIL') if code else ('SKIP' if skipped else 'PASS')
        results.append({'name': name, 'command': command, 'exitCode': code,
                        'status': label, 'attemptExitCodes': attempts,
                        **({'skipReasons': skipped} if skipped else {}),
                        'seconds': round(time.monotonic() - start, 2), 'log': name + '.log',
                        **({'knownFailure': known[base]} if known_failure else {})})
        if label == 'PASS' and base in known:
            label = 'PASS (listed in known_failures.txt — remove it)'
        print(label + ' ' + name, flush=True)
        save_report()
    final_fingerprint, _ = source_fingerprint()
    report['sourceTreeSha256After'] = final_fingerprint
    report['sourceTreeUnchanged'] = fingerprint == final_fingerprint
    report['complete'] = True
    save_report()
    known_count = report['knownFailures']
    unexpected_skips = [row['name'] for row in results if row['status'] == 'SKIP'
                        and row['name'] != 'codec_twitch_live.mjs']
    print(f"{report['passedCommands']}/{report['totalCommands']} command groups passed"
          + (f", {known_count} known legacy failures" if known_count else "")
          + f", {report['skippedCommands']} skipped, {report['failedCommands']} failed"
          + "; Windows/CEF execution is not covered.")
    if args.strict_skips and unexpected_skips:
        print("FAIL: unexpected skips: " + ", ".join(unexpected_skips))
        return 1
    if not report['sourceTreeUnchanged']:
        print('FAIL: app inputs changed during this run; regenerate and repeat checks.')
    return 0 if report['sourceTreeUnchanged'] and all(row['exitCode'] == 0 or row.get('knownFailure') for row in results) else 1


if __name__ == '__main__':
    sys.exit(main())
