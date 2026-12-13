"""Run CStyle read-only on an explicit corpus and summarize source safety results."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import platform
import re
from pathlib import Path
import subprocess
import sys
import time


def peak_memory(process):
    if sys.platform != 'win32':
        import resource

        value = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
        return value if sys.platform == 'darwin' else value * 1024

    import ctypes
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [
            ('cb', wintypes.DWORD),
            ('PageFaultCount', wintypes.DWORD),
            *[(name, ctypes.c_size_t) for name in
              ['PeakWorkingSetSize', 'WorkingSetSize', 'QuotaPeakPagedPoolUsage',
               'QuotaPagedPoolUsage', 'QuotaPeakNonPagedPoolUsage',
               'QuotaNonPagedPoolUsage', 'PagefileUsage', 'PeakPagefileUsage']],
        ]

    counters = Counters()
    counters.cb = ctypes.sizeof(counters)
    get_info = ctypes.WinDLL('psapi', use_last_error=True).GetProcessMemoryInfo
    get_info.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
    get_info.restype = wintypes.BOOL
    # Popen keeps the Windows process handle open after communicate().
    if get_info(int(process._handle), ctypes.byref(counters), counters.cb):
        return counters.PeakWorkingSetSize
    return 0


def run(command, data):
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE) as process:
        output, error = process.communicate(data)
        return process.returncode, output, error.decode(errors='replace').strip(), peak_memory(process)


def evaluate_one(base_command, item):
    language, path = item
    data = path.read_bytes()
    fingerprint = hashlib.sha256(data).hexdigest()
    cmd = [*base_command, language]
    status, output, diagnostic, memory = run(cmd, data)
    peak = memory
    second_pass = None
    if status == 0 and diagnostic:
        category = 'unexpected diagnostic'
    elif status == 0:
        category = 'clean' if data == output else 'changed'
        again, second, secondary_diagnostic, memory = run(cmd, output)
        peak = max(peak, memory)
        second_pass = again == 0 and not secondary_diagnostic and output == second
        if not second_pass:
            category = 'unstable second pass'
            diagnostic = secondary_diagnostic
    elif status != 3 or output != data:
        category = 'unexpected failure'
    elif 'validation failed' in diagnostic:
        category = 'validation failure'
    else:
        category = 'refused'
    record = {
        'path': str(path), 'language': language, 'sha256': fingerprint,
        'category': category, 'second_pass': second_pass, 'diagnostic': diagnostic,
    }
    return record, peak


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cli', type=Path, required=True)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--config', type=Path)
    group.add_argument('--style')
    parser.add_argument('--compiler', default='unspecified',
                        help='compiler and version used to build the formatter')
    parser.add_argument('--jobs', type=int, default=1,
                        help='worker threads for corpus execution (default 1)')
    parser.add_argument('--report', type=Path, help='write a JSON report with full input hashes')
    parser.add_argument('--baseline', type=Path, help='compare with a JSON report on identical inputs')
    parser.add_argument('--quiet-files', action='store_true',
                        help='omit per-file status lines and print only summary')
    parser.add_argument('--c', nargs='+', type=Path, default=[])
    parser.add_argument('--cpp', nargs='+', type=Path, default=[])
    parser.add_argument('--c-list', type=Path, help='UTF-8 file with one C path per line')
    parser.add_argument('--cpp-list', type=Path, help='UTF-8 file with one C++ path per line')
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be >= 1')
    selector = ['--strict', '--config', str(args.config.resolve())] if args.config else ['--style', args.style]
    command = [str(args.cli.resolve()), '--stdin', *selector, '--language']
    def gather(language):
        items = list(getattr(args, language))
        list_file = getattr(args, f'{language}_list')
        if list_file:
            items.extend(Path(line) for line in list_file.read_text(encoding='utf-8').splitlines() if line.strip())
        return sorted({p.resolve() for p in items})
    inputs = [(language, path) for language in ('c', 'cpp') for path in gather(language)]
    if not inputs:
        parser.error('provide at least one corpus file')
    tool_version = subprocess.check_output([command[0], '--version'], text=True).strip()
    print(f'{tool_version} | {platform.platform()} | {args.compiler} | jobs={args.jobs}')
    statuses = Counter()
    refusals = Counter()
    records = []
    peak = 0
    start = time.perf_counter()
    if args.jobs == 1:
        results = [evaluate_one(command, item) for item in inputs]
    else:
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            results = list(pool.map(lambda item: evaluate_one(command, item), inputs))
    for record, memory in results:
        peak = max(peak, memory)
        category = record['category']
        diagnostic = record['diagnostic']
        statuses[category] += 1
        if category == 'refused':
            refusals[re.sub(r'^<stdin>:\d+:\d+: ', '', diagnostic)] += 1
        records.append(record)
        if not args.quiet_files:
            print(f"{category:21} {record['language']:3} {record['sha256'][:12]} {record['path']}"
                  + (f' [{diagnostic}]' if diagnostic else ''))

    elapsed = time.perf_counter() - start
    print(f'{len(inputs)} files, {elapsed:.2f} s, '
          + (f'{peak / 1024**2:.2f} MiB peak child working set' if peak else 'peak memory unavailable'))
    failures = ('unstable second pass', 'unexpected diagnostic', 'validation failure', 'unexpected failure')
    for category in ('changed', 'clean', 'refused', *failures):
        print(f'{category}: {statuses[category]}')
    for reason, count in sorted(refusals.items()):
        print(f'  {count} refused: {reason}')

    config_hash = (hashlib.sha256(args.config.read_bytes()).hexdigest() if args.config
                   else hashlib.sha256(f'style:{args.style}'.encode()).hexdigest())
    report = {
        'formatter': tool_version, 'platform': platform.platform(), 'compiler': args.compiler,
        'style': args.style,
        'config_sha256': config_hash,
        'jobs': args.jobs,
        'elapsed_seconds': elapsed, 'peak_working_set_bytes': peak or None,
        'counts': dict(statuses), 'refusal_reasons': dict(refusals), 'files': records,
    }
    failed = any(statuses[category] for category in failures)
    if args.baseline:
        baseline = json.loads(args.baseline.read_text(encoding='utf-8'))
        report['comparison'] = compare(baseline, report)
        failed |= report['comparison']['comparable'] is False or bool(report['comparison']['regressions'])
    if args.report:
        args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return int(failed)


def compare(before, after):
    def by_input(report):
        return {(row['language'], row['path'], row['sha256']): row['category'] for row in report['files']}

    old = by_input(before)
    new = by_input(after)
    if old.keys() != new.keys() or before['config_sha256'] != after['config_sha256']:
        print('Replacement sample: input hashes, paths, or configuration differ from the baseline.')
        return {'comparable': False, 'newly_supported': [], 'regressions': []}

    good = {'changed', 'clean'}
    newly_supported = [key[1] for key in new if new[key] in good and old[key] not in good]
    regressions = [key[1] for key in new if old[key] in good and new[key] not in good]
    for path in newly_supported:
        print(f'  newly supported: {path}')
    for path in regressions:
        print(f'  regression: {path}')
    print(f'{len(newly_supported)} newly supported, {len(regressions)} regressions')
    return {'comparable': True, 'newly_supported': newly_supported, 'regressions': regressions}


if __name__ == '__main__':
    sys.exit(main())
