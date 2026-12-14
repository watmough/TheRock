# Sourced by setup_builds.sh, build_variant.sh, build_tools.sh and run_checks.sh.
# Every path can be set from the environment before sourcing.
#
#   SDK     prebuilt ROCm SDK the sources are built against (compiler, Comgr, bundled libraries)
#   BUILD   where build trees, install prefixes, test binaries and helpers go
#   MAIN    the rocm-systems checkout that holds the fast-start branch
#   TREES   where one worktree per variant is kept
#   GFX     the GPU the tests and kernels are built for
SDK="${SDK:-$HOME/Development/rocm-ci-sdk}"
BUILD="${BUILD:-$HOME/Development/rocm-fast-start-build}"
MAIN="${MAIN:-$HOME/Development/rocm-systems-fast-start}"
TREES="${TREES:-$HOME/Development/rocm-systems-pr}"
GFX="${GFX:-gfx1151}"
BASE_COMMIT="${BASE_COMMIT:-5c7464188b}"   # develop, where the three pull request branches start

SDK_LIBS="$SDK/lib:$SDK/lib/rocm_sysdeps/lib:$SDK/lib/llvm/lib"
PREFIXES="$SDK;$SDK/lib/rocm_sysdeps;$SDK/lib/llvm"
export PKG_CONFIG_PATH="$SDK/lib/rocm_sysdeps/lib/pkgconfig"
export PATH="$BUILD/venv/bin:$PATH"

# A variant is one source tree built into one install prefix.
#   name     source tree                 what it is
#   develop  $TREES/develop              develop at $BASE_COMMIT, the baseline
#   clock    $TREES/clock                pull request 1
#   npu      $TREES/npu                  pull request 2
#   cache    $TREES/cache                pull request 3
#   all      $TREES/all                  the three pull request branches together on $BASE_COMMIT
#   fast     $MAIN                       the fast-start branch, all three changes on the older base
VARIANTS="develop clock npu cache all fast"
variant_ref() {
  case "$1" in
    develop) echo "$BASE_COMMIT" ;;
    clock) echo users/watmough/rocr-fast-clock-lazy-calibration ;;
    npu) echo users/watmough/rocr-xdna-lazy-device-init ;;
    cache) echo users/watmough/clr-blit-program-cache ;;
    all) echo "$BASE_COMMIT" ;;       # plus the commits of clock, npu and cache: see setup_builds.sh
    fast) echo fast-start ;;
    *) return 1 ;;
  esac
}
variant_tree() { if [ "$1" = fast ]; then echo "$MAIN"; else echo "$TREES/$1"; fi; }
# The install prefix. "fast" keeps the name the report has always given it.
variant_prefix() { if [ "$1" = fast ]; then echo "$BUILD/stage"; else echo "$BUILD/stage-$1"; fi; }
# LD_LIBRARY_PATH that runs a program on a variant: its two runtimes first, the SDK for the rest.
variant_libs() { echo "$(variant_prefix "$1")/lib:$SDK_LIBS"; }

# OpenGL and X11 headers for the HIP runtime: the system's when they are installed, otherwise the
# copies setup_builds.sh unpacks from the distribution's packages (no root needed).
if [ -e /usr/include/GL/gl.h ] && [ -e /usr/include/EGL/egl.h ] && [ -e /usr/include/X11/Xlib.h ]; then
  GL_INCLUDE=""
else
  GL_INCLUDE="$BUILD/deps/gl-devel/usr/include"
fi
