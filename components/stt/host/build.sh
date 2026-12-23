#!/bin/bash
# Builds the host programs:  host/build.sh output_dir [extra compiler flags]
set -e
cd "$(dirname "$0")/.."
out="$1"; shift
mkdir -p "$out"
for program in stt_cli stt_test decoder_test; do
    [ -f host/$program.cpp ] || continue
    ${CXX:-c++} -std=c++20 -O2 -g -Wall -Wextra -Werror -Wno-unused-const-variable "$@" -DSTT_LM_FILE='"src/stt_lm.bin"' \
        -Iinclude -Isrc -Ihost \
        -Iengine/config -Iengine/tlib/inc -Iengine/tlib_ops/inc -Iengine/conformer/inc \
        host/$program.cpp host/stt_port_host.cpp src/stt.cpp src/stt_decoder.cpp src/stt_model.cpp src/stt_lm_data.S \
        engine/conformer/src/*.cpp engine/tlib/src/*.cpp engine/tlib_ops/src/*.cpp engine/tlib_ops/src_default/*.cpp \
        -pthread -o "$out/$program"
done
