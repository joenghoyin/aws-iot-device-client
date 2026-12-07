# SDK patches

`CMakeLists.txt` applies these to the AWS IoT Device SDK it downloads, right after the download, on every
configure. A patch that is already applied is skipped. A patch that no longer applies (for example after
`CMakeLists.txt.awssdk` moves to a newer SDK) stops the build, so the fix is not silently lost.

| Patch | Applies to | Why |
|---|---|---|
| `aws-c-iot-large-stream-id.patch` | `crt/aws-c-iot` | The secure tunnel serializer refused to encode stream ids above 268,435,455 (2^28 − 1), the largest 4-byte varint. Stream ids are chosen by the tunnel source, and iot-tunnel-proxy starts from a random value below 2^30, so most of its tunnels failed: incoming data arrived, but every reply failed with `Failure computing message length while serializing message` (error 34, `AWS_ERROR_INVALID_ARGUMENT`). The encoder already writes 5-byte varints, so only the length estimate needed changing. Present in aws-c-iot v0.2.1 (SDK v1.42.0). |

To add a patch: make the change in `build/<dir>/aws-iot-device-sdk-cpp-v2-src/<subdir>`, run `git diff > patches/<name>.patch`
there, revert the change, and add `<name>.patch|<subdir>` to `AWS_SDK_PATCHES` in `CMakeLists.txt`.
