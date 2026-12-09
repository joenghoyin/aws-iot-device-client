#!/bin/bash
# Cross-compile the AWS IoT Device Client for the Eguana i.MX6UL gateway (armhf) in Docker.
#
# Usage: ./build-imx6ul.sh [--no-tests | --build-only | --test-only] [--rebuild-image] [--clean]
#
#   (default)        build the client and the unit tests, run the tests under qemu, then package both
#   --no-tests       build and package the client only
#   --build-only     build and package the client and the unit tests, without running the tests
#   --test-only      only run the unit tests of an earlier build (log: build/test.log)
#   --rebuild-image  rebuild the build image even if it exists
#   --clean          delete build/armhf first (forces the SDK to be fetched and built again)
#
# Output (stripped): build/imx6ul/aws-iot-device-client, ready to copy to /sbin/aws-iot-device-client on the
# gateway, and build/imx6ul/test-aws-iot-device-client, the unit tests. See docs/BUILD_IMX6UL.md.
set -euo pipefail

IMAGE=aws-iot-dc-imx6ul-builder
BUILD_DIR=build/armhf
OUTPUT=build/imx6ul/aws-iot-device-client
TEST_OUTPUT=build/imx6ul/test-aws-iot-device-client
# Highest glibc symbol version the binary may need; the gateway image has glibc 2.32.
MAX_GLIBC=2.32

build_tests=1
run_tests=1
build=1
rebuild_image=0
clean=0
for arg in "$@"; do
    case "$arg" in
        --no-tests) build_tests=0; run_tests=0 ;;
        --build-only) run_tests=0 ;;
        --test-only) build=0 ;;
        --rebuild-image) rebuild_image=1 ;;
        --clean) clean=1 ;;
        -h|--help) sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $arg" >&2; exit 2 ;;
    esac
done

cd "$(dirname "$0")"
repo=$(pwd)

# Only one build at a time: concurrent runs share build/armhf, and --clean or the SDK download in one run
# breaks the other.
mkdir -p build
LOCK_FILE=build/.build-imx6ul.lock
# Open without truncating, so a run that can't get the lock can still read the PID of the run holding it
exec 9<>"$LOCK_FILE"
if ! flock -n 9; then
    holder=$(head -c 20 "$LOCK_FILE" 2>/dev/null | tr -dc '0-9')
    echo "ERROR: another ./build-imx6ul.sh is already running in $repo." >&2
    if [[ -n "$holder" ]] && state=$(ps -o stat= -p "$holder" 2>/dev/null); then
        if [[ "$state" == T* ]]; then
            echo "       It is suspended (PID $holder, probably stopped with Ctrl-Z) and still holds the build." >&2
            echo "       End it with: kill -TERM $holder; kill -CONT $holder   (or 'kill %1' in the terminal that started it)" >&2
        else
            echo "       PID $holder is still building. Wait for it, or stop it with: kill $holder" >&2
        fi
    else
        echo "       Wait for it or stop it first." >&2
    fi
    exit 1
fi
echo $$ > "$LOCK_FILE"

# Containers started by this run carry this label, so Ctrl-C or a failure stops them too
# (stopping the docker client alone leaves the container running).
RUN_LABEL="build-imx6ul=$$"
cleanup() {
    # docker kill, not stop: bash as the container's PID 1 ignores SIGTERM, so stop would wait 10 s
    docker ps -q --filter "label=$RUN_LABEL" | xargs -r docker kill >/dev/null 2>&1 || true
}
trap cleanup EXIT
trap 'echo; echo "==> Stopping (Ctrl-C): stopping the build containers..." >&2; exit 130' INT
trap 'exit 143' TERM

if [[ $rebuild_image == 1 ]] || ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    echo "==> Building image $IMAGE"
    docker build -t "$IMAGE" -f cmake-toolchain/Dockerfile.imx6ul cmake-toolchain
fi

if [[ $build == 0 && $clean == 1 ]]; then
    echo "ERROR: --test-only runs the tests of an earlier build; it can't be combined with --clean" >&2
    exit 2
fi

if [[ $clean == 1 ]]; then
    echo "==> Removing $BUILD_DIR"
    rm -rf "$BUILD_DIR"
fi
mkdir -p "$BUILD_DIR"

targets="aws-iot-device-client"
[[ $build_tests == 1 ]] && targets="$targets test-aws-iot-device-client"

# Run as the calling user so build files are not owned by root.
in_docker() {
    # 9>&-: the docker client must not inherit the lock, or a leftover client would block new runs
    docker run --rm --label "$RUN_LABEL" -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$repo":/src -w /src/"$BUILD_DIR" \
        "$IMAGE" bash -c "$1" 9>&-
}

# One-line status for a running step, read from its log.
step_status() {
    local step=$1 line
    case "$step" in
        configure)
            line=$(tr '\r' '\n' < build/cmake.log 2>/dev/null | grep -a -E "^Cloning into|^-- " | tail -1)
            if [[ "$line" == Cloning* ]]; then
                local part size
                part=$(sed -E "s|.*/([^/']+)'.*|\1|" <<< "$line")
                size=$(du -sm "$BUILD_DIR/aws-iot-device-sdk-cpp-v2-src" 2>/dev/null | cut -f1)
                echo "downloading the AWS SDK: $part (${size:-0} MB so far)"
            elif [[ -n "$line" ]]; then
                echo "${line#-- }"
            else
                echo "starting"
            fi
            ;;
        build)
            line=$(grep -a -o -E "^\[ *[0-9]+%\].*" build/make.log 2>/dev/null | tail -1)
            if [[ -n "$line" ]]; then
                local pct what
                # Parallel jobs print percentages out of order: show the highest reached so far
                pct=$(grep -a -o -E "^\[ *[0-9]+%" build/make.log | tr -dc '0-9\n' | sort -n | tail -1)%
                what=$(sed -E 's/^\[ *[0-9]+%\] *//; s|Building (C\|CXX) object .*/([^/]+)\.o$|compiling \2|' <<< "$line")
                echo "$pct  $what"
            else
                echo "starting"
            fi
            ;;
        test)
            local done current
            done=$(grep -a -c "^\[       OK \]" build/test.log 2>/dev/null)
            current=$(grep -a -o -E "^\[ RUN      \] .*" build/test.log 2>/dev/null | tail -1 | sed 's/^\[ RUN      \] //')
            echo "${done:-0} passed${current:+, running $current}"
            ;;
    esac
}

# Run a docker step in the background and show its progress until it finishes.
# In a terminal the status line is redrawn in place; otherwise a line is printed when it changes.
with_progress() {
    local step=$1 cmd=$2 pid status=0 start last="" now line
    in_docker "$cmd" &
    pid=$!
    start=$SECONDS
    while kill -0 "$pid" 2>/dev/null; do
        sleep 3
        kill -0 "$pid" 2>/dev/null || break
        now=$((SECONDS - start))
        line=$(printf '    [%d:%02d] %s' $((now / 60)) $((now % 60)) "$(step_status "$step")")
        if [[ -t 1 ]]; then
            printf '\r\033[K%s' "${line:0:$(( $(tput cols 2>/dev/null || echo 120) - 1 ))}"
        elif [[ "${line#*] }" != "$last" ]]; then
            echo "$line"
            last=${line#*] }
        fi
    done
    [[ -t 1 ]] && printf '\r\033[K'
    wait "$pid" || status=$?
    return $status
}

run_unit_tests() {
    if [[ ! -x "$BUILD_DIR/test/test-aws-iot-device-client" ]]; then
        echo "ERROR: no unit tests in $BUILD_DIR: build them first (./build-imx6ul.sh --build-only)" >&2
        exit 1
    fi
    echo "==> Running unit tests under qemu-arm (log: build/test.log)"
    # Some tests expect these paths to exist.
    with_progress test "mkdir -p /tmp/aws-iot-device-client-test && touch /tmp/aws-iot-device-client-test-file && \
        qemu-arm -L /usr/arm-linux-gnueabihf test/test-aws-iot-device-client > ../test.log 2>&1; \
        status=\$?; grep -a -E '^\[  (PASSED|FAILED) ' ../test.log; exit \$status"
}

if [[ $build == 0 ]]; then
    run_unit_tests
    exit 0
fi

if [[ ! -d "$BUILD_DIR/aws-iot-device-sdk-cpp-v2-src" ]]; then
    echo "==> First build in this folder: configure downloads the AWS IoT Device SDK (about 2.3 GB) and the whole"
    echo "    build takes 10-20 minutes. Later builds only recompile what changed."
fi

echo "==> Configuring (log: build/cmake.log)"
# -static-libstdc++/-static-libgcc: the binary must not depend on the gateway's C++ runtime.
# BUILD_TEST_DEPS stays ON: the test directory needs GoogleTest even when only the client is built.
# GIT_VERSION: the version (shown by -v/--version and in the log) comes from the nearest git tag, e.g. v1.10.1.8-f75e325, with
# "-dirty" when built from uncommitted changes. WRITE_VERSION_FILE=OFF keeps the tracked .version file unchanged.
with_progress configure "cmake ../.. \
    -DCMAKE_TOOLCHAIN_FILE=../../cmake-toolchain/Toolchain-armhf.cmake \
    -DCMAKE_BUILD_TYPE=MinSizeRel \
    -DBUILD_TEST_DEPS=ON \
    -DGIT_VERSION=ON \
    -DWRITE_VERSION_FILE=OFF \
    -DCMAKE_EXE_LINKER_FLAGS='-static-libstdc++ -static-libgcc' > ../cmake.log 2>&1 \
    || { grep -a -A5 'CMake Error' ../cmake.log | head -40; exit 1; }"

echo "==> Building $targets (log: build/make.log)"
with_progress build "make -j\$(nproc) $targets > ../make.log 2>&1 \
    || { grep -a -n -m25 -E 'error|undefined reference' ../make.log; exit 1; }"

if [[ $run_tests == 1 ]]; then
    run_unit_tests
fi

# The highest glibc symbol version a binary needs; it must not be newer than the gateway's.
check_glibc() {
    local needed
    needed=$(in_docker "arm-linux-gnueabihf-objdump -T /src/$1 | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1")
    needed=${needed#GLIBC_}
    if [[ "$(printf '%s\n%s\n' "$needed" "$MAX_GLIBC" | sort -V | tail -1)" != "$MAX_GLIBC" ]]; then
        echo "ERROR: $1 needs glibc $needed but the gateway has $MAX_GLIBC" >&2
        exit 1
    fi
    echo "$needed"
}

mkdir -p "$(dirname "$OUTPUT")"
rm -f "$TEST_OUTPUT"  # never leave the tests of an older build next to this one
echo "==> Stripping to $OUTPUT"
in_docker "arm-linux-gnueabihf-strip -o /src/$OUTPUT aws-iot-device-client"
needed=$(check_glibc "$OUTPUT")
if [[ $build_tests == 1 ]]; then
    echo "==> Stripping to $TEST_OUTPUT"
    in_docker "arm-linux-gnueabihf-strip -o /src/$TEST_OUTPUT test/test-aws-iot-device-client"
    test_needed=$(check_glibc "$TEST_OUTPUT")
fi

version=$(in_docker "qemu-arm -L /usr/arm-linux-gnueabihf /src/$OUTPUT --version")

echo
echo "Built $OUTPUT"
echo "  version: $version"
echo "  size:   $(stat -c %s "$OUTPUT") bytes"
echo "  glibc:  needs $needed (gateway has $MAX_GLIBC)"
echo "  sha256: $(sha256sum "$OUTPUT" | cut -d' ' -f1)"
if [[ $build_tests == 1 ]]; then
    echo "Built $TEST_OUTPUT"
    echo "  size:   $(stat -c %s "$TEST_OUTPUT") bytes"
    echo "  glibc:  needs $test_needed (gateway has $MAX_GLIBC)"
    echo "  sha256: $(sha256sum "$TEST_OUTPUT" | cut -d' ' -f1)"
fi
