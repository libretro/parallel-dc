#!/bin/sh
# The core's C, as MSVC's C89 takes it (AGENTS.md: MSVC C89, gradually):
# every .c file of the core's own that the build compiles (not deps/ or
# libretro-common/, which are others'), with the build's own flags, compiled
# again as -std=c89 -pedantic (and again with no recompilers, and with no
# MMU, where a file has code for that), declarations after statements, functions
# called undeclared (C89 takes them as int f(), as MSVC does) and every
# warning an error. The headers they include are held to it with them -
# types.h, which every file includes, first among them. Third-party
# headers (deps/, libretro-common/) are system headers here. The test
# programs built with the core's own flags alone are held to it too.
#
# And the build has no C++ at all.
#
#   sh tools/c89/c89_check.sh [make arguments...]
#
# CC (default cc) is the compiler; the make arguments, the build's (e.g.
# platform=win CC=x86_64-w64-mingw32-gcc for the Windows files).
set -e
cd "$(dirname "$0")/../.."
CC=${CC:-cc}
flags=$(make -s -f Makefile -f - "$@" c89-flags <<'MK'
c89-flags: ; @echo $(INCFLAGS) $(CFLAGS) $(MFLAGS) ; echo $(filter core/% ./core/%,$(SOURCES_C)) ; echo $(filter %.cpp %.cc %.cxx %.C,$(SOURCES_C) $(SOURCES_ASM))
MK
)
cflags=$(echo "$flags" | sed -n 1p | sed 's/ -std=[^ ]*//g; s/ -c / /g' \
   | sed 's#-I\(\./\)\{0,1\}core/deps#-isystem ./core/deps#g; s#-I\(\./\)\{0,1\}core/libretro-common#-isystem ./core/libretro-common#g')
files=$(echo "$flags" | sed -n 2p | tr ' ' '\n' | sed 's#^\./##' | grep -v '^core/deps/\|^core/libretro-common/' | sort -u)
# (and the test programs built with the core's own flags alone: a name the
# system's headers have of their own - Windows's far, near, TEXT - breaks
# them where the build has those headers and nowhere else, so they are held
# to this with the core's files. The rest have flags of their own, and their
# run scripts build them.)
files="$files $(ls tools/patch/*.c tools/reios/gdrom_hle_test.c 2>/dev/null)"
fails=0
n=0
# (and none of the build's is C++: the core is C)
cxx=$(echo "$flags" | sed -n 3p)
if [ -n "$cxx" ]; then
   echo "  $cxx"
   echo "c89_check: FAIL: C++ in the build"
   fails=$((fails + 1))
fi
# (a file with code for where there is no recompiler - the DSP's
# interpreter where there is a DSP recompiler - is held to it there too)
NOREC="-DFEAT_SHREC=DYNAREC_NONE -DFEAT_AREC=DYNAREC_NONE -DFEAT_DSPREC=DYNAREC_NONE"
# (and a file with code for a build with no MMU, or that has mmu.h's)
NOMMU="-DNO_MMU"
for f in $files; do
   n=$((n + 1))
   for extra in "" "$NOREC" "$NOMMU"; do
      # (a test program is built one way, its run script's)
      case $f in tools/*) [ -z "$extra" ] || break ;; esac
      case $extra in
      "$NOREC") grep -q 'FEAT_[A-Z]*REC' "$f" || continue ;;
      "$NOMMU") grep -q 'NO_MMU\|mmu\.h' "$f" || continue ;;
      esac
      # (the core options' texts are longer than the 509 characters C89
      # promises: MSVC, the C89 compiler there is, takes 2048)
      # (a comment opened inside another, and a function named as a newer
      # C library names one of its own: tools/c89/newer_libc.h)
      if ! out=$($CC $cflags $extra -std=c89 -pedantic -Wno-long-long -Wno-variadic-macros -Wno-overlength-strings -Werror \
            -Wdeclaration-after-statement -Werror=implicit-function-declaration -Werror=comment \
            -include tools/c89/newer_libc.h -fsyntax-only "$f" 2>&1); then
         echo "$out" | grep -m 5 "error" | sed "s#^#  #"
         case $extra in
         "$NOREC") echo "c89_check: FAIL: $f (no recompilers)" ;;
         "$NOMMU") echo "c89_check: FAIL: $f (no MMU)" ;;
         *) echo "c89_check: FAIL: $f" ;;
         esac
         fails=$((fails + 1))
         break
      fi
   done
   # (a // comment on a directive's line is no comment to C89 but part of
   # the directive - a macro's body, unseen while only #ifdef reads it -
   # and MSVC takes it as one: held to /* */ there too, the file's own
   # lines and the macros of the core's headers it includes)
   cpp=$( { sed 's#"\([^"\\]\|\\.\)*"#""#g' "$f" | grep -n '^[[:space:]]*#.*//' | sed "s#^#$f:#"
      $CC $cflags -std=c89 -dD -E "$f" 2>/dev/null | awk '
         /^# [0-9]+ "/ { sys = ($0 ~ / 3( |$)/); file = $3; next }
         !sys && /^#[ \t]*define/ { t = $0; gsub(/"([^"\\]|\\.)*"/, "\"\"", t); if (t ~ /\/\//) print file ": " $0 }'; } \
      | sort -u)
   if [ -n "$cpp" ]; then
      echo "$cpp" | sed "s#^#  #"
      echo "c89_check: FAIL: $f (a // comment on a directive's line)"
      fails=$((fails + 1))
   fi
done
[ $fails -eq 0 ] || { echo "c89_check: $fails of $n files not C89"; exit 1; }
echo "c89_check: $n files, all C89"
