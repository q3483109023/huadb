#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$PWD"
mkdir -p results/validation
(
  echo "=== source revision ==="
  git rev-parse HEAD
  git status --short
  echo "=== environment ==="
  uname -a
  g++ --version
  cmake --version
  python3 --version
  echo "=== baseline ==="
  make lab5
  echo "=== advanced ==="
  ./build/debug/bin/sqllogictest test/advanced/*.test
  echo "=== observability and buffer regression ==="
  python3 scripts/verify_observability.py
  python3 scripts/compare_buffer_strategies.py
  echo "=== committed CSV audit ==="
  python3 scripts/audit_course_results.py
  echo "PASS: complete course-final validation"
) 2>&1 | tee "$ROOT/results/validation/regression.log"
