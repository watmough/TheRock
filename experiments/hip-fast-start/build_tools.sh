#!/usr/bin/env bash
# Builds the helper programs of this folder into $BUILD/tools (see env.sh), against the SDK.
# Run any of them on a variant with:  LD_LIBRARY_PATH="$(variant_libs NAME)" $BUILD/tools/<program>
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$here/env.sh"
out="$BUILD/tools"; mkdir -p "$out"
rpath="-Wl,-rpath-link,$SDK/lib:$SDK/lib/rocm_sysdeps/lib"

# HIP programs. -isystem for the reason given in setup_builds.sh.
hip() { LD_LIBRARY_PATH="$SDK_LIBS" "$SDK/lib/llvm/bin/clang++" -x hip --hip-path="$SDK" \
          --offload-arch="$GFX" -isystem "$SDK/include" -O2 -w "$@" -L"$SDK/lib" -lamdhip64 $rpath; }
hip -fno-builtin-memcpy "$here/hipbench.cpp" -o "$out/hipbench"
hip "$here/blittest.cpp" -o "$out/blittest"
hip "$here/initonly.cpp" -o "$out/initonly"

# ROCR programs.
for p in timertest aietest geotest; do
  g++ -O2 -std=c++17 -isystem "$SDK/include" "$here/$p.cpp" -o "$out/$p" -L"$SDK/lib" \
    -lhsa-runtime64 -lpthread $rpath
done
g++ -O2 -std=c++17 -isystem "$SDK/include" "$here/tools/firstwait.cpp" -o "$out/firstwait" \
  -L"$SDK/lib" -lhsa-runtime64 $rpath
g++ -O2 -std=c++17 -isystem "$SDK/include" "$here/tools/gpuclock.cpp" -o "$out/gpuclock" \
  -L"$SDK/lib" -lhsa-runtime64 $rpath
g++ -O2 -std=c++17 -isystem "$SDK/include" "$here/tools/profcheck.cpp" -o "$out/profcheck" \
  -L"$SDK/lib" -lhsa-runtime64 $rpath

# Programs that only load one library, to time what loading it costs.
gcc -O2 "$here/tools/empty.c" -o "$out/load_none"
gcc -O2 "$here/tools/empty.c" -o "$out/load_hsa" -Wl,--no-as-needed -L"$SDK/lib" -lhsa-runtime64 $rpath
gcc -O2 "$here/tools/empty.c" -o "$out/load_hip" -Wl,--no-as-needed -L"$SDK/lib" -lamdhip64 $rpath
gcc -O2 "$here/tools/empty.c" -o "$out/load_comgr" -Wl,--no-as-needed -L"$SDK/lib" -lamd_comgr $rpath

# LD_PRELOAD shims.
uapi="$(variant_tree fast)/projects/rocr-runtime/runtime/hsa-runtime/core/driver/xdna"
gcc -O2 -shared -fPIC -I"$uapi/uapi" -I"$uapi" -I"$SDK/lib/rocm_sysdeps/include" \
  "$here/tools/failgeo.c" -o "$out/failgeo.so" -ldl
for s in cqtrace cqdelay hidecomgr; do
  gcc -O2 -shared -fPIC "$here/tools/$s.c" -o "$out/$s.so" -ldl
done
cp "$here/tools/ab.py" "$here/tools/strace_gaps.py" "$here/runbench.py" "$out/"
echo "$(ls "$out" | wc -l) files in $out"
