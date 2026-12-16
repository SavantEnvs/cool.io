#!/usr/bin/env bash
#
# mayhem/build.sh — build cool.io's C extension (ext/cool.io + vendored libev) into the fuzz
# harnesses and into the test interpreter mayhem/test.sh runs upstream's rspec suite with.
#
# Runs inside the commit image as `mayhem` in /mayhem. Uses the base image's build contract
# (CC, CXX, SANITIZER_FLAGS, LIB_FUZZING_ENGINE, DEBUG_FLAGS, STANDALONE_FUZZ_MAIN, SRC).
# Needs only the apt ruby-dev/ruby-rspec installed by mayhem/Dockerfile: no network, re-runnable.
set -euo pipefail

# clang rejects SOURCE_DATE_EPOCH='' (empty) — it must be unset or a valid integer.
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH

# `=` (not `:=`) for SANITIZER_FLAGS so an explicit empty value builds with no sanitizers.
: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${SRC:=/mayhem}"
export SANITIZER_FLAGS DEBUG_FLAGS CC CXX LIB_FUZZING_ENGINE MAYHEM_JOBS COVERAGE_FLAGS

cd "$SRC"

# Ruby headers/libs of the image's ruby (apt ruby-dev); Debian ships no ruby .pc for pkg-config.
RUBY_HDR=$(ruby -rrbconfig -e 'print RbConfig::CONFIG["rubyhdrdir"]')
RUBY_ARCHHDR=$(ruby -rrbconfig -e 'print RbConfig::CONFIG["rubyarchhdrdir"]')
RUBY_LIBDIR=$(ruby -rrbconfig -e 'print RbConfig::CONFIG["libdir"]')
RUBY_LIB=$(ruby -rrbconfig -e 'print RbConfig::CONFIG["LIBRUBYARG_SHARED"]')
RUBY_LIBS=$(ruby -rrbconfig -e 'print RbConfig::CONFIG["LIBS"]')
RUBY_CFLAGS="-I$RUBY_HDR -I$RUBY_ARCHHDR"
RUBY_LDFLAGS="-L$RUBY_LIBDIR $RUBY_LIB $RUBY_LIBS -lm"

# The defines ext/cool.io/extconf.rb produces on Linux.
EXT_DEFS="-DEV_USE_SELECT -DEV_USE_POLL -DEV_USE_EPOLL -DHAVE_SYS_RESOURCE_H -DHAVE_LINUX_PROCFS"
EXT_SRCS="buffer.c cool.io_ext.c iowatcher.c libev.c loop.c stat_watcher.c timer_watcher.c utils.c watcher.c"
EXT_INC="-I$SRC/ext/cool.io -I$SRC/ext/libev"
WARN="-Wno-pointer-sign -Wno-comment -Wno-unused-value -Wno-parentheses -Wno-deprecated-declarations"

# compile_ext <outdir> <cflags...>: compile the extension's C sources (libev.c #includes ev.c).
compile_ext() {
  local out="$1"; shift
  mkdir -p "$out"
  local objs=()
  for f in $EXT_SRCS; do
    $CC "$@" $WARN $EXT_DEFS $EXT_INC $RUBY_CFLAGS -c "$SRC/ext/cool.io/$f" -o "$out/${f%.c}.o"
    objs+=("$out/${f%.c}.o")
  done
  rm -f "$out/libcoolio.a"
  ar rcs "$out/libcoolio.a" "${objs[@]}"
}

# 1) The extension itself, instrumented (ASan+UBSan halting, DWARF 3). libruby stays an
#    uninstrumented system library, like any apt dependency.
#    SanCov (-fsanitize=fuzzer-no-link) goes on every fuzz-build TU unconditionally, also when
#    SANITIZER_FLAGS is empty: $LIB_FUZZING_ENGINE only instruments what it is compiled into.
FUZZ_OUT="$SRC/mayhem/build-fuzz"
COV="-fsanitize=fuzzer-no-link"
compile_ext "$FUZZ_OUT" -O1 $SANITIZER_FLAGS $COV $DEBUG_FLAGS
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$FUZZ_OUT/lsan_off.o"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o "$FUZZ_OUT/standalone_main.o"

# 2) Harnesses: a libFuzzer binary and a standalone reproducer each.
for h in fuzz_buffer fuzz_buffer_io; do
  $CC -O1 $SANITIZER_FLAGS $COV $DEBUG_FLAGS $RUBY_CFLAGS -c "$SRC/mayhem/harnesses/$h.c" -o "$FUZZ_OUT/$h.o"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$FUZZ_OUT/$h.o" "$FUZZ_OUT/libcoolio.a" \
      "$FUZZ_OUT/lsan_off.o" $RUBY_LDFLAGS -o "$SRC/$h"
  $CXX $SANITIZER_FLAGS $COV $DEBUG_FLAGS "$FUZZ_OUT/standalone_main.o" "$FUZZ_OUT/$h.o" \
      "$FUZZ_OUT/libcoolio.a" "$FUZZ_OUT/lsan_off.o" $RUBY_LDFLAGS -o "$SRC/$h-standalone"
done

# 3) Test build with NORMAL flags: a ruby interpreter with the extension linked in
#    (mayhem/coolio_ruby.c), which mayhem/test.sh uses to run upstream's rspec suite.
TEST_OUT="$SRC/mayhem/build-test"
compile_ext "$TEST_OUT" -O2 $COVERAGE_FLAGS
$CC -O2 $COVERAGE_FLAGS $RUBY_CFLAGS -c "$SRC/mayhem/coolio_ruby.c" -o "$TEST_OUT/coolio_ruby.o"
$CC $COVERAGE_FLAGS "$TEST_OUT/coolio_ruby.o" "$TEST_OUT/libcoolio.a" $RUBY_LDFLAGS \
    -o "$TEST_OUT/coolio-ruby"
echo "build.sh: OK"
