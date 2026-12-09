# Building for the Eguana i.MX6UL gateway

How to cross-compile the Device Client for the i.MX6UL gateway (armhf, Cortex-A7), test it, and install it.

- [Quick start](#quick-start)
- [What the build does](#what-the-build-does)
- [Installing on a gateway](#installing-on-a-gateway)
- [Checking it works](#checking-it-works)
- [Gateway-specific behaviour](#gateway-specific-behaviour)
- [Troubleshooting](#troubleshooting)

[*Back To The Main Readme*](../README.md)

## Quick start

Requirements: Linux with Docker, and internet access (the build fetches the AWS IoT Device SDK, GoogleTest and
OpenSSL).

```
./build-imx6ul.sh
```

The result is `build/imx6ul/aws-iot-device-client`: a stripped binary of about 4 MB. The unit tests are packaged next
to it as `build/imx6ul/test-aws-iot-device-client` (about 9 MB). The script prints the client's version, and for
each binary its SHA-256 and the highest glibc version it needs.

The version comes from the nearest git tag and always ends with the commit it was built from. On or after one of our
release tags it is `<tag>-<commit>`, for example `v1.10.1.1-imx6ul-fec4a57`. After an upstream tag it also counts
the commits since it: `v1.10.1.8-f75e325` is 8 commits after `v1.10.1`. A `-dirty` suffix means the build
included uncommitted changes. To release, tag the commit and push the tag: GitHub Actions builds, tests and publishes it (see
[VERSION.md](VERSION.md#releasing)). On a gateway, `aws-iot-device-client -v` (or `--version`) prints the version,
and the client logs it at startup: `Now running AWS IoT Device Client version …`.

| Option | Effect |
|---|---|
| `--no-tests` | Build only the client. Skips building, running and packaging the unit tests. |
| `--build-only` | Build and package the client and the unit tests, without running the tests. |
| `--test-only` | Only run the unit tests of an earlier build. Nothing is configured, built or packaged. |
| `--rebuild-image` | Rebuild the Docker build image, for example after editing its Dockerfile. |
| `--clean` | Delete `build/armhf` first. The SDK is then fetched and built again. |

The first run takes a while (about 10–20 minutes): it builds the Docker image, downloads the AWS IoT Device SDK
(about 2.3 GB with its submodules) and compiles it. Later runs only recompile what changed.

While a step runs, the script shows its progress on one line, updated every few seconds: the SDK part being
downloaded during configure, the build percentage and the file being compiled, then the number of tests passed.
When the output isn't a terminal (for example piped to a file), a line is printed each time the status changes.

Logs are in `build/cmake.log`, `build/make.log` and `build/test.log`.

Run one build at a time per checkout: the script refuses to start while another run is building in the same
folder, and names that run. Ctrl-C stops the run and its Docker containers within a few seconds. Don't use Ctrl-Z:
a suspended run keeps holding the build (see [Troubleshooting](#troubleshooting)).

## What the build does

1. **Build image.** `cmake-toolchain/Dockerfile.imx6ul` creates `aws-iot-dc-imx6ul-builder`. It holds:
   - Ubuntu 20.04 with `arm-linux-gnueabihf` GCC 9. Ubuntu 20.04 is chosen on purpose: its glibc (2.31) is older
     than the gateway's (2.32), so the binary runs there. Newer Ubuntu releases link against a glibc the gateway
     doesn't have.
   - OpenSSL 1.1.1w, cross-compiled for armhf.
   - `qemu-user`, to run the ARM unit tests on an x86 machine.
2. **Configure.** CMake runs with `cmake-toolchain/Toolchain-armhf.cmake`, `MinSizeRel`,
   `-static-libstdc++ -static-libgcc`, and `-DGIT_VERSION=ON -DWRITE_VERSION_FILE=OFF` (version from git, without
   rewriting the tracked `.version` file). After downloading the SDK, CMake applies the fixes in `patches/`
   (see [patches/README.md](../patches/README.md)). The configure log shows `Applied SDK patch: …`.
3. **Build.** It builds the client and, unless `--no-tests` is given, the unit-test binary.
4. **Test.** The unit tests run under `qemu-arm`. The script stops if any test fails. `--build-only` skips this
   step and `--test-only` runs only this step.
5. **Package.** The binaries are stripped to `build/imx6ul/aws-iot-device-client` and
   `build/imx6ul/test-aws-iot-device-client`. The script checks that neither needs anything newer than glibc 2.32.

The packaged unit tests can also run on a gateway. Some tests expect two paths to exist:
```
mkdir -p /tmp/aws-iot-device-client-test && touch /tmp/aws-iot-device-client-test-file
./test-aws-iot-device-client
```
They pass under qemu; they haven't been run on a gateway yet.

OpenSSL, libstdc++ and libgcc are linked statically. The binary only needs the C library on the gateway:
`libc`, `libm`, `libpthread`, `libdl` and `ld-linux-armhf`.

To build by hand without the script, run the same steps in the image:

```
docker build -t aws-iot-dc-imx6ul-builder -f cmake-toolchain/Dockerfile.imx6ul cmake-toolchain
mkdir -p build/armhf
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD":/src -w /src/build/armhf aws-iot-dc-imx6ul-builder \
  bash -c "cmake ../.. -DCMAKE_TOOLCHAIN_FILE=../../cmake-toolchain/Toolchain-armhf.cmake \
           -DCMAKE_BUILD_TYPE=MinSizeRel -DGIT_VERSION=OFF \
           -DCMAKE_EXE_LINKER_FLAGS='-static-libstdc++ -static-libgcc' \
           && make -j\$(nproc) aws-iot-device-client"
```

## Installing on a gateway

The gateway runs the client as `/sbin/aws-iot-device-client`, from `/etc/init.d/aws-iot-device-client`.

1. Start SSH on the gateway, either from the serial console or with **Start SSH** in the admin web UI:
   ```
   /etc/init.d/dropbear start
   ```
   Once the new client is installed, an `SSH` secure tunnel starts dropbear by itself.
2. Copy the binary. Use `-O`: dropbear has no SFTP server, so scp has to use the old protocol.
   ```
   scp -O build/imx6ul/aws-iot-device-client root@10.3.2.1:/tmp/aws-iot-device-client
   ```
3. On the gateway, check the SHA-256 against the one the build printed, and the version:
   ```
   sha256sum /tmp/aws-iot-device-client
   /tmp/aws-iot-device-client -v
   ```
4. Still on the gateway, keep the old binary and install the new one:
   ```
   /etc/init.d/aws-iot-device-client stop
   cp /sbin/aws-iot-device-client /sbin/aws-iot-device-client.orig
   cp /tmp/aws-iot-device-client /sbin/aws-iot-device-client
   chmod 755 /sbin/aws-iot-device-client
   /etc/init.d/aws-iot-device-client start
   ```

To roll back, copy `/sbin/aws-iot-device-client.orig` back into place and restart the service.

## Checking it works

The client logs to `/var/log/aws-iot-device-client/aws-iot-device-client.log`. The SDK logs to `sdk.log` in the
same directory.

- **Heartbeat.** `cat /var/run/watchdog.aws-iot-device-client` shows a number close to the first field of
  `/proc/uptime`. It is updated every minute.
- **SSH tunnel.** With dropbear stopped, opening an `SSH` tunnel logs `SSH tunnel requested; starting SSH server`
  and then `SSH server is listening on 10.3.2.1:22`.
- **Every tunnel.** On stream start, the log shows the service, the destination and
  `Stream started: service_id='…'`. Replies must not produce `OnSendDataComplete errorCode=…` errors.

For more detail, set `"sdk-log-level": "DEBUG"` in `/etc/aws-iot-device-client.json` and restart the client.
Set it back to `WARN` afterwards: DEBUG logs are large.

## Gateway-specific behaviour

This build differs from upstream in the ways below. Source references are in `source/tunneling/README.md`.

### Service mapping

| Service ID | Destination | Started on demand |
|---|---|---|
| `SSH` | `10.3.2.1:22` | dropbear (`/etc/init.d/dropbear start`) |
| `GW` | `10.3.2.1:8080` (gateway web UI) | — |
| `TIVA`, `eth3` up | `169.254.0.5:502` | — |
| `TIVA`, `eth3` down | `10.3.2.1:502` | `stty` on `/dev/ttys/rs485_1`, then a `socat` TCP-to-RS485 bridge bound to 10.3.2.1 |
| `TIVA_0` … `TIVA_9` | `169.254.0.6` … `169.254.0.15`, port 502 (Interlake nodes) | — |
| `TIVA_<ip>[:<port>]` | `<ip>`, in `169.254.0.5` … `169.254.0.254`; port defaults to 502 | — |
| `VNC` | `127.0.0.1:5900` (upstream default) | — |

AWS only allows `[a-zA-Z0-9:_-]` in service IDs, so write explicit TIVA addresses with `-` between the octets:
`TIVA_169-254-0-106:502`. The client also accepts the dotted form, but AWS rejects it when the tunnel is opened.

### Other changes

- **Watchdog heartbeat.** `/etc/watchdog.d/aws-iot-device-client-check.sh` reboots the gateway if
  `/var/run/watchdog.aws-iot-device-client` is more than 30 minutes old while the client runs. The client writes
  the system uptime to that file every minute (`source/util/WatchdogHeartbeat.cpp`). Upstream doesn't write it.
  Don't install an upstream build on a gateway without this.
- **Reply tagging.** AWS can start a tunnel's streams with a service ID (protocol V2) or a connection ID (V3).
  Data sent back to the source carries the same IDs (`SecureTunnelingContext::OnStreamStarted`). Upstream sent
  untagged data, which the SDK drops as a protocol mismatch on V2/V3 streams.
- **Large stream ids.** iot-tunnel-proxy starts its stream ids at a random value below 2^30. The SDK refused to
  encode ids above 268,435,455, so replies on most proxy tunnels failed with error 34. The build patches the SDK
  to allow them (`patches/aws-c-iot-large-stream-id.patch`), so the proxy needs no change.
- **dropbear's 15-minute limit.** The gateway watchdog stops dropbear after 15 minutes. The next `SSH` tunnel
  starts it again.
- **socat keeps running.** The `socat` bridge stays up after the tunnel closes, as on earlier Eguana builds.

## Troubleshooting

| Symptom | Cause and fix |
|---|---|
| `GLIBC_2.xx not found` on the gateway | The binary was built with a newer toolchain. Use `./build-imx6ul.sh`, which uses Ubuntu 20.04. |
| `Could NOT find GTest` during configure | `BUILD_TEST_DEPS` was set to `OFF`. Leave it `ON`: the test directory needs GoogleTest even for `--no-tests`. |
| SSH tunnel: `TcpForward::OnConnectionResult error_code=1047` | Nothing is listening on 10.3.2.1:22. Check `/etc/init.d/dropbear start` by hand, and look for the client's dropbear messages in its log. |
| Tunnel data one way only; `OnSendDataComplete errorCode=13339`, or `Protocol Version mismatch` in `sdk.log` | The client predates the reply-tagging fix. Rebuild from this tree. |
| Tunnel data one way only; `OnSendDataComplete errorCode=34`, or `Failure computing message length while serializing message` in `sdk.log` | The SDK patch for large stream ids is missing. Check `build/cmake.log` for `Applied SDK patch` or `SDK patch already applied`, then rebuild. |
| Gateway reboots about 30 minutes after installing | The client isn't writing the watchdog heartbeat. Check `/var/run/watchdog.aws-iot-device-client` is being updated. |
| `Failed to clone 'crt/aws-lc'`, `Unable to read current working directory`, or `does not contain a CMakeLists.txt` during configure | The SDK download was interrupted, for example by a network drop or a second build deleting the folder. Run `./build-imx6ul.sh --clean`. |
| `another ./build-imx6ul.sh is already running` | Another run holds the build. The message gives its PID. If it says the run is suspended (Ctrl-Z), end it with the `kill` commands it prints, or `kill %1` in the terminal that started it. |
| Nothing seems to happen during "Configuring" on a first build | The SDK download (about 2.3 GB) is running; the status line shows its progress. Older versions of the script printed nothing: watch `build/cmake.log`. |
| `scp: … sftp-server: not found` | Add `-O` to `scp`. |
