# Version

How the Device Client version is set, how to read it, and how to release a new version.

- [Reading the version](#reading-the-version)
- [Version format](#version-format)
- [Tag naming](#tag-naming)
- [Releasing](#releasing)
- [Merging upstream changes](#merging-upstream-changes)
- [How it works](#how-it-works)
- [Troubleshooting](#troubleshooting)

[*Back To The Main Readme*](../README.md)

## Reading the version

On a device, `-v` or `--version` prints the version and exits:

```
aws-iot-device-client -v
v1.10.1.1-imx6ul-fec4a57
```

The client also logs it at startup:

```
[INFO]  {Main.cpp}: Now running AWS IoT Device Client version v1.10.1.1-imx6ul-fec4a57
```

`build-imx6ul.sh` prints the version of every binary it builds.

The version always ends with the commit the binary was built from. To see the exact source of a binary, check out
that commit:

```
git checkout fec4a57
```

## Version format

The version comes from the nearest git tag whose name starts with `v` and a digit:

| Built from | Version | Example |
|---|---|---|
| A commit with one of our release tags | `<tag>-<commit>` | `v1.10.1.1-imx6ul-fec4a57` |
| A commit after one of our release tags | `<tag>-<commit>` | `v1.10.1.1-imx6ul-a1b2c3d` |
| A commit with an upstream tag | `<tag>-<commit>` | `v1.10.1-7f9547b` |
| N commits after an upstream tag | `<tag>.<N>-<commit>` | `v1.10.1.8-f75e325` (8 commits after `v1.10.1`) |
| Any of the above, with uncommitted changes | the above plus `-dirty` | `v1.10.1.1-imx6ul-a1b2c3d-dirty` |

Upstream tags are those of the form `vX`, `vX.Y` or `vX.Y.Z`. Only these get the commit count `.N`. Any other tag,
such as our four-number `-imx6ul` tags, is followed by the commit alone.

A release build and a later build from the same tag differ only in the commit (`v1.10.1.1-imx6ul-fec4a57` vs
`v1.10.1.1-imx6ul-a1b2c3d`). A build is the release only if its commit is the tagged commit.

`-dirty` means the binary was built from a working tree with uncommitted changes to tracked files, so the commit
alone doesn't describe its source. Never ship a `-dirty` build.

## Tag naming

Release tags have the form:

```
v<upstream version>.<revision>-imx6ul
```

- `<upstream version>` is the upstream release the code is based on: the latest upstream tag merged into the
  branch, for example `1.10.1`.
- `<revision>` counts our releases on that upstream version: `1` for the first, then `2`, `3` and so on.
- `-imx6ul` marks it as a gateway build and keeps it apart from upstream tags.

Examples:

| Tag | Meaning |
|---|---|
| `v1.10.1.1-imx6ul` | First gateway release based on upstream v1.10.1 |
| `v1.10.1.2-imx6ul` | Second gateway release, same upstream base |
| `v1.11.0.1-imx6ul` | First gateway release after merging upstream v1.11.0 (revision starts again at 1) |

Rules:

- The name must start with `v` and a digit. Other tags are ignored for versioning.
- Tag the commit you release, on the branch you build from. The script only sees tags in the history of the commit
  being built.
- Use annotated tags (`git tag -a`) and put the release notes in the message. Lightweight tags also work.
- Don't move or delete a tag once it has been pushed or shipped: binaries in the field refer to it.

## Releasing

1. **Commit everything.** `git status` must show no changes to tracked files.
2. **Tag the release commit:**
   ```
   git tag -a v1.10.1.1-imx6ul -m "v1.10.1.1-imx6ul: <summary of changes>"
   ```
3. **Push the branch and the tag:**
   ```
   git push origin imx6ul-gateway v1.10.1.1-imx6ul
   ```
4. **Let GitHub Actions build and release it.** The tag push starts the
   [Gateway release](../.github/workflows/release-imx6ul.yml) workflow for any tag matching `v[0-9]*-imx6ul*`
   (such as `v1.10.1.1-imx6ul` or `v1.10.1.1-imx6ul-gateway`). It:
   - refuses a lightweight tag: the tag's message is the release notes;
   - builds the client and the unit tests from scratch (`./build-imx6ul.sh --clean --build-only`);
   - runs all unit tests under qemu, as a separate step (`./build-imx6ul.sh --test-only`);
   - checks that the client reports the tag followed by the tagged commit (e.g. `v1.10.1.1-imx6ul-fec4a57`),
     without `-dirty`;
   - creates the GitHub release for the tag, with the tag's message as notes and `aws-iot-device-client`,
     `test-aws-iot-device-client` and a `.sha256` file for each attached.

   Every run keeps the binaries, checksums and build and test logs as a build artifact, and shows the test result and
   checksums on the run page. If it fails, fix the problem in a new commit and tag a new revision (don't move a pushed
   tag). Re-running the workflow for a tag whose release exists replaces the attached files.

   **Run workflow** on the Actions tab builds and tests any branch without releasing it. GitHub doesn't run workflows
   in a fork until they are enabled on its Actions tab.

   To build a release by hand instead, run `./build-imx6ul.sh --clean`, check the version as above
   (`git rev-parse --short v1.10.1.1-imx6ul^{commit}` gives the tagged commit), and attach both binaries and
   their checksums to a release:
   ```
   cd build/imx6ul
   for f in aws-iot-device-client test-aws-iot-device-client; do sha256sum "$f" > "$f.sha256"; done
   gh release create v1.10.1.1-imx6ul aws-iot-device-client aws-iot-device-client.sha256 \
     test-aws-iot-device-client test-aws-iot-device-client.sha256 --title v1.10.1.1-imx6ul --notes-from-tag
   ```
5. **Install it** on gateways from the release (see [BUILD_IMX6UL.md](BUILD_IMX6UL.md#installing-on-a-gateway)), check
   the SHA-256 against the release's `.sha256` file, and check `aws-iot-device-client -v` on one of them.

## Merging upstream changes

After merging a new upstream release, both the new upstream tag and our last release tag are in the history.
`git describe` picks the one it finds nearest, which depends on the shape of the history, so the version may show
either of them:

| Step | Version |
|---|---|
| Released | `v1.10.1.1-imx6ul-fec4a57` |
| Merged upstream up to `v1.10.2` | usually `v1.10.2.<N>-9d8e7f6`, possibly `v1.10.1.1-imx6ul-9d8e7f6` |
| Tagged the next release | `v1.10.2.1-imx6ul-<commit>` |

Either way the commit identifies the build. After merging, tag a new release with the new upstream version in the
name before shipping. On the tagged commit the version is always that tag.

Merge upstream with `git merge` or `git rebase`. Both keep upstream's tags reachable. Commits copied by hand, for
example with cherry-pick, don't bring the upstream tags with them.

## How it works

[CMakeLists.txt.versioning](../CMakeLists.txt.versioning) calculates the version when CMake configures the build,
and writes it to `Version.h` (`DEVICE_CLIENT_VERSION_FULL`). It runs:

| Command | Gives |
|---|---|
| `git describe --tags --abbrev=0 --match "v[0-9]*"` | the nearest tag |
| `git rev-list <tag>..HEAD --count` | the number of commits since the tag |
| `git rev-parse --short HEAD` | the commit |
| `git status --porcelain --untracked-files=no` | whether tracked files have changes (`-dirty`) |

Untracked files don't make a build `-dirty`, and neither does `.version`, which the script may write itself.

The version is calculated at configure time. `build-imx6ul.sh` configures on every run, so it always picks up new
commits and tags.

### CMake options

| Option | Default | Effect |
|---|---|---|
| `GIT_VERSION` | `ON` | Calculate the version from git. With `OFF`, read it from `.version`. |
| `WRITE_VERSION_FILE` | `ON` | Write the version calculated from git to `.version`. `build-imx6ul.sh` sets `OFF`, so builds don't change this tracked file. |

### The `.version` file

`.version` is the fallback for builds without git tags, such as a source archive or a shallow clone. Its format is:

```
<full version>*<tag>*<major>*<minor>*<patch>*<commits since tag>*<commit>
```

The binary uses the first two fields: the full version (`-v`, log) and the tag. Builds from git with tags never
read it, so it only needs updating if you distribute source archives. To update it, configure once with
`-DWRITE_VERSION_FILE=ON` on the release commit and commit the result.

## Troubleshooting

| Symptom | Cause and fix |
|---|---|
| Version shows another tag than the release you tagged | The tag isn't in the history of the commit you built, isn't in this clone, or another tag is nearer. Run `git describe --tags --match "v[0-9]*"` to see which tag is found, and `git fetch --tags` to get pushed tags. |
| Unexpected `-dirty` | A tracked file has uncommitted changes. Run `git status`. Commit or discard the changes and rebuild. |
| Version is an old one such as `v1.10.0-af44d15` | It came from `.version`, because git found no tag: a shallow clone, a clone without tags, or `-DGIT_VERSION=OFF`. Run `git fetch --tags` (and `git fetch --unshallow` for a shallow clone) and rebuild. |
| Version didn't change after a new commit or tag | The build wasn't reconfigured. `build-imx6ul.sh` always reconfigures; for manual builds, run `cmake` again. |
| `-v` prints an empty line | A binary built before the `.version` fallback was fixed. Rebuild. |

[*Back To The Top*](#version)
