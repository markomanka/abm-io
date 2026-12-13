#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Runs abm-gen on BioDynaMo's own agent and behaviour classes (issue #10) through the
# build step the fork calls (abmio_biodynamo_descriptions, cmake/abmioGenerate.cmake),
# compares the result with tests/generator/biodynamo/expected.txt, checked by hand, and
# compiles it against the fork's headers (tests/generator/biodynamo/compile_check.cc).
#
#   scripts/abm-gen-biodynamo.sh BDM_DIR [OUT]
#
# BDM_DIR is a checkout of the fork at the commit in tests/generator/biodynamo/FORK_COMMIT
# (src/ and third_party/cpptoml/ are enough: headers only, no build). The headers of
# BioDynaMo's current dependencies and a Clang of libclang's major version come from the
# active conda environment ($CONDA_PREFIX). With OUT, the output is also written there,
# to update expected.txt.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
bdm="$(cd "$1" && pwd)"
dir="$here/tests/generator/biodynamo"
: "${CONDA_PREFIX:?activate the conda environment of the CI job (docs/GENERATOR.md)}"

want="$(tr -d '[:space:]' < "$dir/FORK_COMMIT")"
have="$(git -C "$bdm" rev-parse HEAD)"
if [ "$have" != "$want" ]; then
  echo "abm-gen-biodynamo: the fork is at $have, FORK_COMMIT says $want" >&2
  exit 1
fi

# Clang takes the newest GCC directory it finds, which need not be the one holding the
# C++ headers (on GitHub's runner on 22 November 2026, a 16.2.0 directory without them
# stood beside the pinned 14.4.0 headers). Name the one that holds them.
cxxdirs=( "$CONDA_PREFIX"/lib/gcc/*/*/include/c++ )
if [ "${#cxxdirs[@]}" -ne 1 ] || [ ! -d "${cxxdirs[0]}" ]; then
  echo "abm-gen-biodynamo: expected one GCC C++ library in the environment, found: ${cxxdirs[*]}" >&2
  exit 1
fi
gccdir="$(dirname "$(dirname "${cxxdirs[0]}")")"
if [ ! -f "$gccdir/crtbegin.o" ]; then
  echo "abm-gen-biodynamo: $gccdir has C++ headers but is not a whole GCC installation;" \
       "libgcc-devel and libstdcxx-devel must have the same version" >&2
  exit 1
fi
tmp="$(mktemp -d)"
cat > "$tmp/clang++" <<WRAPPER
#!/usr/bin/env bash
exec "$CONDA_PREFIX/bin/clang++" --gcc-install-dir="$gccdir" "\$@"
WRAPPER
chmod +x "$tmp/clang++"
if ! listing="$("$tmp/clang++" -E -x c++ - -v < /dev/null 2>&1)"; then
  printf '%s\n' "$listing" >&2
  echo "abm-gen-biodynamo: the compiler failed (above)" >&2
  exit 1
fi
echo "abm-gen-biodynamo: the compiler's include directories, the only ones searched:"
printf '%s\n' "$listing" | sed -n '/search starts here/,/End of search list/p'
# Through the build step the fork calls, abmio_biodynamo_descriptions, on a target
# standing in for one of bdm_add_executable's (tests/generator/biodynamo/CMakeLists.txt).
# Nothing links, so CMake's check of the compiler builds a static library only.
build="$tmp/build"
cmake -S "$dir" -B "$build" -DBDM_DIR="$bdm" -DCMAKE_CXX_COMPILER="$tmp/clang++" \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DPython3_EXECUTABLE="$(command -v python3)"
cmake --build "$build" --target model
out="$build/generated/abmio_descriptions.h"
if [ $# -ge 2 ]; then
  cp "$out" "$2"
fi
if diff -u "$dir/expected.txt" "$out"; then
  echo "abm-gen-biodynamo: the output matches expected.txt"
else
  echo "abm-gen-biodynamo: the output differs from expected.txt (above)" >&2
  exit 1
fi
# The output must also compile against the fork's headers: the specialisations
# name members BioDynaMo keeps private, which the fork befriends through its
# own declaration of abmio::TypeTraits (core/util/abmio_friend.h). Compiled with
# either declaration first (check_fork, check_schema); nothing is linked.
for order in fork schema; do
  if cmake --build "$build" --target "check_$order"; then
    echo "abm-gen-biodynamo: the output compiles against the fork's headers (check_$order)"
  else
    echo "abm-gen-biodynamo: the output does not compile against the fork's headers (check_$order, above)" >&2
    exit 1
  fi
done
