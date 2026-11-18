"""Exercise the real SQL buffer pool in isolated databases (Python 3)."""
from pathlib import Path
import re
import subprocess
import tempfile

SHELL = Path(__file__).resolve().parents[1] / 'build/debug/bin/shell'
WORKLOADS = {
    'sequential': list(range(8)) * 3,
    'hotspot': [0, 1, 0, 1, 2, 0, 1, 3, 0, 1, 4, 0, 1, 5, 0, 1, 6, 0, 1, 7] * 3,
    'cycle_fits': list(range(5)) * 4,
}

def run(sql):
    with tempfile.TemporaryDirectory(prefix='huadb-cache-') as directory:
        result = subprocess.run([str(SHELL), '-s'], input=sql, text=True,
                                capture_output=True, cwd=directory, timeout=30)
        assert result.returncode == 0 and not result.stderr, result.stdout + result.stderr
        return result.stdout

print('| workload | strategy | hits | misses | evictions | hit rate |')
print('| --- | --- | ---: | ---: | ---: | ---: |')
for workload, sequence in WORKLOADS.items():
    for strategy in ('lru', 'clock'):
        setup = ''.join(f'CREATE TABLE cache_{i}(id int);\nINSERT INTO cache_{i} VALUES ({i});\n'
                        for i in range(8))
        queries = ''.join(f'SELECT id FROM cache_{i};\n' for i in sequence)
        output = run(setup + f'SET buffer_strategy = {strategy};\nflush;\n'
                     'SET reset_buffer_stats = true;\n' + queries + 'SHOW buffer_stats;\n')
        rows = re.findall(r'^(?:cache_\d+|dirty_\d+)\.id \n(\d+) ', output, re.MULTILINE)
        assert list(map(int, rows)) == sequence, output
        match = re.search(r'strategy=(\w+) hits=(\d+) misses=(\d+) new_pages=(\d+) '
                          r'evictions=(\d+) dirty_writes=(\d+) hit_rate=([\d.]+)', output)
        assert match, output
        policy, hits, misses, new, evictions, writes, rate = match.groups()
        assert policy == strategy and int(new) == 0 and int(writes) == 0, output
        assert int(hits) + int(misses) >= len(sequence), output
        assert int(evictions) == max(0, int(misses) - 5), output
        if workload == 'cycle_fits':
            assert int(misses) == 5, output
        print(f'| {workload} | {policy} | {hits} | {misses} | {evictions} | {rate} |')

# Dirty eviction, policy switches and engine restart must preserve user data.
output = run('SET buffer_strategy = clock;\n' +
             ''.join(f'CREATE TABLE dirty_{i}(id int);\nINSERT INTO dirty_{i} VALUES ({i});\n'
                     for i in range(8)) +
             'SHOW buffer_stats;\nSET buffer_strategy = lru;\nSET buffer_strategy = clock;\n'
             'restart;\nSHOW buffer_strategy;\n' +
             ''.join(f'SELECT id FROM dirty_{i};\n' for i in range(8)))
assert list(map(int, re.findall(r'^(?:cache_\d+|dirty_\d+)\.id \n(\d+) ', output, re.MULTILINE))) == list(range(8)), output
assert int(re.search(r'dirty_writes=(\d+)', output).group(1)) > 0, output
print('PASS: SQL results, counters, dirty eviction, policy switching and restart persistence')

# Existing buffer_pool test asserts the exact LRU victim order and I/O counts;
# keep that test unchanged in make lab5, and run other cases under CLOCK.
ROOT = SHELL.parents[3]
with tempfile.TemporaryDirectory(prefix='huadb-clock-suite-') as directory:
    files = []
    for original in sorted((ROOT / 'test').glob('lab[0-5]/*.test')):
        if original.name == '50-buffer_pool.test':
            continue
        copied = Path(directory) / original.parent.name / original.name
        copied.parent.mkdir(exist_ok=True)
        copied.write_text('statement ok\nSET buffer_strategy = clock;\n\n' + original.read_text())
        files.append(str(copied))
    assert len(files) == 27
    result = subprocess.run([str(SHELL.parent / 'sqllogictest'), *files], cwd=directory,
                            text=True, capture_output=True, timeout=60)
    assert result.returncode == 0, result.stdout + result.stderr
print('PASS: 27 policy-independent regression cases entered with CLOCK (restart resets engine settings)')
