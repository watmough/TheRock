#!/usr/bin/env bash
# Builds ROCR and the HIP runtime (CLR) from one variant's source tree into its install prefix.
#
#   build_variant.sh NAME [--fresh|--rocr-only]   NAME: develop, clock, npu, cache, all or fast
#                                                 (see env.sh), or any tree under $TREES
#
# --rocr-only builds ROCR alone, for a change that does not touch the HIP runtime; programs run on
# such a variant take the HIP runtime from the SDK.
#
# The build trees are $BUILD/rocr-NAME and $BUILD/clr-NAME and are kept, so a second run only
# compiles what changed. --fresh configures them again from nothing.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$here/env.sh"
name="${1:?variant name}"; fresh="${2:-}"
tree="$(variant_tree "$name")"; prefix="$(variant_prefix "$name")"; src="$tree/projects"
[ -d "$src/rocr-runtime" ] || { echo "no source tree for $name at $tree: run setup_builds.sh"; exit 1; }
[ "$fresh" = --fresh ] && rm -rf "$BUILD/rocr-$name" "$BUILD/clr-$name" "$prefix"

if [ ! -f "$BUILD/rocr-$name/build.ninja" ]; then
  cmake -S "$src/rocr-runtime" -B "$BUILD/rocr-$name" -GNinja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DBUILD_SHARED_LIBS=ON -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_PREFIX_PATH="$PREFIXES" > "$BUILD/rocr-$name.configure.log" 2>&1
fi
ninja -C "$BUILD/rocr-$name" install > "$BUILD/rocr-$name.build.log" 2>&1
if [ "$fresh" = --rocr-only ]; then
  echo "$name: $(git -C "$tree" rev-parse --short=10 HEAD) -> $prefix/lib (ROCR only)"; exit 0
fi

if [ ! -f "$BUILD/clr-$name/build.ninja" ]; then
  gl=()
  if [ -n "$GL_INCLUDE" ]; then
    gl=(-DOPENGL_INCLUDE_DIR="$GL_INCLUDE" -DOPENGL_opengl_LIBRARY=/usr/lib64/libOpenGL.so.0
        -DOPENGL_glx_LIBRARY=/usr/lib64/libGLX.so.0
        -DCMAKE_C_FLAGS="-isystem $GL_INCLUDE" -DCMAKE_CXX_FLAGS="-isystem $GL_INCLUDE")
  fi
  cmake -S "$src/clr" -B "$BUILD/clr-$name" -GNinja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DHIP_PLATFORM=amd -DHIP_COMMON_DIR="$src/hip" -DCLR_BUILD_HIP=ON -DROCM_KPACK_ENABLED=ON \
    -DUSE_NEW_HOSTCALL_IMPL=OFF -DHIPCC_BIN_DIR= -DPython3_EXECUTABLE="$BUILD/venv/bin/python" \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_PREFIX_PATH="$PREFIXES" \
    "${gl[@]}" > "$BUILD/clr-$name.configure.log" 2>&1
fi
ninja -C "$BUILD/clr-$name" install > "$BUILD/clr-$name.build.log" 2>&1
# The HIP build writes this generated header back into the source tree.
git -C "$tree" checkout -q -- projects/clr/hipamd/include/hip/amd_detail/hip_prof_str.h 2>/dev/null || true

echo "$name: $(git -C "$tree" rev-parse --short=10 HEAD) -> $prefix/lib"
