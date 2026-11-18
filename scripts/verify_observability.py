"""Run feature checks in temporary databases; requires a built shell and Python 3."""
from pathlib import Path
import re
import subprocess
import tempfile

SHELL = Path(__file__).resolve().parents[1] / 'build/debug/bin/shell'
SETUP = '''CREATE TABLE obs_a(id int);
CREATE TABLE obs_b(id int);
CREATE TABLE obs_c(id int);
INSERT INTO obs_a VALUES (1),(2),(3);
INSERT INTO obs_b VALUES (2),(3);
INSERT INTO obs_c VALUES (2);
'''
QUERY = 'SELECT a.id FROM obs_a a JOIN obs_b b ON a.id=b.id WHERE a.id>1 ORDER BY a.id;'

def run(sql):
    with tempfile.TemporaryDirectory(prefix='huadb-observe-') as directory:
        result = subprocess.run([str(SHELL), '-s'], input=SETUP + sql, text=True,
                                capture_output=True, cwd=directory, timeout=30)
        assert result.returncode == 0 and not result.stderr, result.stdout + result.stderr
        return result.stdout

baseline = run(QUERY)
assert 'Execution profile' not in baseline and 'Optimization decisions' not in baseline
for optimizer in ('false', 'true'):
    output = run(f'SET enable_optimizer = {optimizer};\nSET enable_profile = true;\n{QUERY}\n'
                 f'SET enable_profile = false;\n{QUERY}\n')
    assert output.count('===Execution profile===') == 1, output
    assert output.count('a.id \n2 \n3 \n') == 2, output
    assert re.search(r'0 \| Projection:.*\| 2 \| 2 \| 1 \| 3', output), output
    assert 'disk accesses=' in output, output
trace = run('SET enable_optimizer_trace = true;\nEXPLAIN (optimizer) ' + QUERY + '\n')
assert 'Predicate pushdown: changed' in trace and 'Before:' in trace and 'After:' in trace, trace
trace = run('''ANALYZE obs_a;
ANALYZE obs_b;
ANALYZE obs_c;
SET enable_optimizer_trace = true;
SET join_order_algorithm = greedy;
EXPLAIN (optimizer) SELECT a.id FROM obs_a a, obs_b b, obs_c c WHERE a.id=b.id AND b.id=c.id;
''')
assert 'Greedy seed:' in trace and 'Candidate:' in trace and 'Selected:' in trace, trace
print('PASS: default output, profile toggle, optimizer result equivalence, row counts, pushdown trace, greedy decisions')
