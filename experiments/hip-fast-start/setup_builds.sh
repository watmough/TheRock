#!/usr/bin/env bash
# Puts back everything needed to build and test the HIP start-up changes, from the sources and
# the prebuilt SDK. Safe to run again: each step is skipped when its result is already there.
#
#   setup_builds.sh [--fresh]      --fresh rebuilds the variants and the tests from nothing
#
# What it makes, all under $BUILD (see env.sh):
#   venv/            Python with the modules the builds and the report need
#   deps/            yaml-cpp (for rocrtst) and, if the system has none, OpenGL and X11 headers
#   $TREES/NAME      one worktree per pull request branch and one for the develop baseline
#   stage-NAME/      ROCR and the HIP runtime built from each variant ("stage" for fast-start;
#                    stage-all is the three pull requests together on the current base)
#   rocrtst/         the ROCR test suite, built from the develop tree
#   aie-tests/       the NPU tests that need no kernel toolchain, built from the npu tree
#   hip-tests/       MemoryTest1 of the HIP test suite, built from the cache tree
#   tools/           the helper programs in this folder (build_tools.sh)
#
# Needs: the SDK at $SDK, gcc, cmake, ninja, git, python3, and network access the first time.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$here/env.sh"
fresh="${1:-}"
mkdir -p "$BUILD" "$TREES"
step() { echo "== $*"; }

step "Python environment"
if ! "$BUILD/venv/bin/python" -c "import cxxheaderparser, matplotlib, yaml" 2>/dev/null; then
  python3 -m venv "$BUILD/venv"
  "$BUILD/venv/bin/pip" install -q cxxheaderparser matplotlib pyyaml clang-format==18.1.4
fi

step "yaml-cpp"
if [ ! -f "$BUILD/deps/lib/cmake/yaml-cpp/yaml-cpp-config.cmake" ]; then
  mkdir -p "$BUILD/deps-src" && cd "$BUILD/deps-src"
  [ -d yaml-cpp-0.8.0 ] || { curl -sL -o yaml-cpp.tar.gz https://github.com/jbeder/yaml-cpp/archive/refs/tags/0.8.0.tar.gz
                             tar xf yaml-cpp.tar.gz; }
  # 0.8.0 predates CMake 4 and needs <cstdint> spelled out for current GCC.
  cmake -S yaml-cpp-0.8.0 -B yaml-build -GNinja -DCMAKE_BUILD_TYPE=Release -DYAML_CPP_BUILD_TESTS=OFF \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_CXX_FLAGS='-include cstdint' \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_INSTALL_PREFIX="$BUILD/deps" > yaml-configure.log 2>&1
  ninja -C yaml-build install > yaml-build.log 2>&1
fi

step "OpenGL and X11 headers"
if [ -z "$GL_INCLUDE" ]; then echo "   the system's"
elif [ -e "$GL_INCLUDE/GL/gl.h" ] && [ -e "$GL_INCLUDE/X11/Xlib.h" ]; then echo "   local copies in $GL_INCLUDE"
else
  # Without root: fetch the distribution's own header packages and unpack them here.
  rm -rf "$BUILD/deps-rpm" && mkdir -p "$BUILD/deps-rpm" "$BUILD/deps/gl-devel" && cd "$BUILD/deps-rpm"
  dnf -q download --arch x86_64 --arch noarch --skip-unavailable \
    libglvnd-devel libglvnd-core-devel libX11-devel xorg-x11-proto-devel
  for r in *.rpm; do rpm -K "$r" >/dev/null; (cd "$BUILD/deps/gl-devel" && rpm2cpio "$BUILD/deps-rpm/$r" | cpio -idm --quiet); done
  echo "   unpacked into $GL_INCLUDE"
fi

step "Source trees"
for name in $VARIANTS; do
  [ "$name" = fast ] || [ "$name" = all ] && continue
  tree="$(variant_tree "$name")"; ref="$(variant_ref "$name")"
  if [ ! -e "$tree/.git" ]; then
    # Full checkouts (900 MB each). A sparse one would be a tenth of that, but turning sparse
    # checkout on rewrites the configuration of the repository these trees share.
    if [ "$name" = develop ]; then git -C "$MAIN" worktree add -q --detach "$tree" "$ref"
    else git -C "$MAIN" worktree add -q "$tree" "$ref"; fi
  fi
  echo "   $name: $tree at $(git -C "$tree" rev-parse --short=10 HEAD)"
done
echo "   fast: $MAIN at $(git -C "$MAIN" rev-parse --short=10 HEAD) ($(git -C "$MAIN" rev-parse --abbrev-ref HEAD))"

# "all" is the three pull request branches together: a detached tree at the base with each
# branch's commits picked onto it. It belongs to no branch and is never pushed; it is made again
# whenever one of the three branches has moved.
tree="$(variant_tree all)"
heads="$(for n in clock npu cache; do git -C "$MAIN" rev-parse "$(variant_ref $n)"; done | tr '\n' ' ')"
[ -e "$tree/.git" ] || git -C "$MAIN" worktree add -q --detach "$tree" "$BASE_COMMIT"
stamp="$(git -C "$tree" rev-parse --git-dir)/variant-heads"
if [ "$(cat "$stamp" 2>/dev/null)" != "$heads" ]; then
  git -C "$tree" checkout -q --detach "$BASE_COMMIT"
  for n in clock npu cache; do
    git -C "$tree" -c user.name=local -c user.email=local@localhost cherry-pick \
      "$BASE_COMMIT..$(variant_ref $n)" > /dev/null 2>&1 || { git -C "$tree" cherry-pick --abort
      echo "   all: the commits of $n do not apply on top of the others"; exit 1; }
  done
  echo "$heads" > "$stamp"
fi
echo "   all: $tree at $(git -C "$tree" rev-parse --short=10 HEAD) (clock + npu + cache on $BASE_COMMIT)"

step "Runtimes"
for name in $VARIANTS; do "$here/build_variant.sh" "$name" $fresh | sed 's/^/   /'; done

step "ROCR test suite (from the develop tree)"
[ "$fresh" = --fresh ] && rm -rf "$BUILD/rocrtst"
if [ ! -f "$BUILD/rocrtst/build.ninja" ]; then
  cmake -S "$(variant_tree develop)/projects/rocr-runtime/rocrtst/suites/test_common" -B "$BUILD/rocrtst" \
    -GNinja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DTARGET_DEVICES="$GFX" \
    -DCMAKE_PREFIX_PATH="$PREFIXES;$BUILD/deps" > "$BUILD/rocrtst.configure.log" 2>&1
fi
LD_LIBRARY_PATH="$SDK_LIBS" ninja -C "$BUILD/rocrtst" > "$BUILD/rocrtst.build.log" 2>&1
echo "   $BUILD/rocrtst/$GFX/rocrtst64"

step "NPU tests (from the npu tree)"
[ "$fresh" = --fresh ] && rm -rf "$BUILD/aie-tests"
if [ ! -f "$BUILD/aie-tests/build.ninja" ]; then
  cmake -S "$(variant_tree npu)/projects/rocr-runtime/rocrtst/suites/aie" -B "$BUILD/aie-tests" -GNinja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH="$SDK;$SDK/lib/rocm_sysdeps" \
    > "$BUILD/aie-tests.configure.log" 2>&1
fi
LD_LIBRARY_PATH="$SDK_LIBS" ninja -C "$BUILD/aie-tests" > "$BUILD/aie-tests.build.log" 2>&1
echo "   $BUILD/aie-tests/test_{discovery,error_callback,memory,pointer_info}"

step "HIP memory tests (from the cache tree)"
[ "$fresh" = --fresh ] && rm -rf "$BUILD/hip-tests"
if [ ! -f "$BUILD/hip-tests/build.ninja" ]; then
  # -isystem: the compiler searches /usr/local/include before --hip-path, so an older ROCm
  # installed there would otherwise supply the HIP headers.
  PATH="$SDK/bin:$PATH" LD_LIBRARY_PATH="$SDK_LIBS" cmake -GNinja \
    -S "$(variant_tree cache)/projects/hip-tests/catch" -B "$BUILD/hip-tests" -DHIP_PLATFORM=amd \
    -DCMAKE_PREFIX_PATH="$SDK;$BUILD/deps;$SDK/lib/rocm_sysdeps" -DROCM_PATH="$SDK" -DHIP_PATH="$SDK" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_CONTRACT_TESTS=OFF -DNUMA="$SDK/lib/rocm_sysdeps/lib/libnuma.so" \
    -DNUMA_INCLUDE_DIR="$SDK/lib/rocm_sysdeps/include" -DCMAKE_HIP_FLAGS="-isystem $SDK/include" \
    -DCMAKE_CXX_FLAGS="-isystem $SDK/include" > "$BUILD/hip-tests.configure.log" 2>&1
fi
PATH="$SDK/bin:$PATH" LD_LIBRARY_PATH="$SDK_LIBS" ninja -C "$BUILD/hip-tests" MemoryTest1 \
  hipBlitProgramCache_Exe > "$BUILD/hip-tests.build.log" 2>&1
echo "   $BUILD/hip-tests/catch_tests/unit/memory/MemoryTest1"

step "Helper programs"
"$here/build_tools.sh" | sed 's/^/   /'
echo "done. Next: $here/run_checks.sh develop all"
