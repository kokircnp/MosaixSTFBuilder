#!/bin/bash
set -e

cd "$(dirname "$0")"

SRC="$(realpath ../../ARTBL11-1/nestdaq-user-impl)"
FLAGS="$SRC/build/CMakeFiles/TimeFrameBuilder.dir/flags.make"

DEFINES=$(sed -n 's/^CXX_DEFINES = //p' "$FLAGS")
INCLUDES=$(sed -n 's/^CXX_INCLUDES = //p' "$FLAGS")
CXXFLAGS=$(sed -n 's/^CXX_FLAGS = //p' "$FLAGS")

mkdir -p build

/usr/bin/c++ $DEFINES $INCLUDES $CXXFLAGS \
    -c TimeFrameBuilder.cxx \
    -o build/TimeFrameBuilder.cxx.o

sed \
    -e 's|CMakeFiles/TimeFrameBuilder.dir/TimeFrameBuilder.cxx.o|build/TimeFrameBuilder.cxx.o|g' \
    -e 's|-o TimeFrameBuilder |-o build/TimeFrameBuilder |g' \
    -e "s|utility/libUtility.a|$SRC/build/utility/libUtility.a|g" \
    -e "s|emulator/libAmQTdcModule.a|$SRC/build/emulator/libAmQTdcModule.a|g" \
    -e "s|sqlite/libsqlite3.a|$SRC/build/sqlite/libsqlite3.a|g" \
    "$SRC/build/CMakeFiles/TimeFrameBuilder.dir/link.txt" \
    > build/link.sh

bash build/link.sh

echo "TimeFrameBuilder build completed"
