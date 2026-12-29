#!/bin/bash
# Prints a backtrace of all threads from each core file in a folder. Their names are core.<pid>.<program>, as the kernel
# writes them for the pattern core.%p.%E: with a ! for each / of the program's path.
# usage: backtraces.sh FOLDER
set -u
shopt -s nullglob
cores=("$1"/core.*)
if [ ${#cores[@]} -eq 0 ]; then
  echo "No test has left a core file: none crashed."
  exit 0
fi
command -v gdb >/dev/null || sudo apt-get install -y -q --no-install-recommends gdb >/dev/null
for core in "${cores[@]}"; do
  name=$(basename "$core")
  program=${name#core.*.}
  program=${program//!//}
  echo "::group::Backtrace of $program ($name)"
  # The thread that crashed comes first, with its variables.
  gdb -batch -ex 'bt full' -ex 'thread apply all bt' "$program" "$core" 2>&1
  echo "::endgroup::"
done
