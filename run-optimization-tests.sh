#!/usr/bin/env bash
set -euo pipefail
TASK_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if (( $# == 0 )); then
    exec python3 "$TASK_ROOT/tools/optimization_suite.py" --run --allow-gpu
fi
exec python3 "$TASK_ROOT/tools/optimization_suite.py" "$@"
