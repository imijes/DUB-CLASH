# Soundclash

FM-1 firmware built on [fm1-base](https://github.com/charlesvestal/fm1-base) and
[felucca-bsp](https://github.com/hugelton/felucca-bsp) (MPL-2.0).

## Layout

| Path | What |
| --- | --- |
| `app/` | The Soundclash firmware (started from `base/template/`) |
| `base/` | Submodule: fm1-base, pinned. Upstream reference, not edited here |
| `base/bsp/` | fm1-base's own submodule: felucca-bsp, at the commit fm1-base pins |
| `build.sh` | `base/tools/build.py app` with its flags passed through |
| `tests/run_tests.sh` | Host-simulator checks, run by the release workflow |
| `.github/workflows/release.yml` | Tagged releases through `zvenson/fm1-build@v1` |

## Getting started

    git clone --recursive https://github.com/imijes/Soundclash
    ./build.sh --host && sh tests/run_tests.sh   # host simulator
    ./build.sh --web                            # browser emulator
    ./build.sh                                  # FM-1 package (JieLi toolchain + AC79 SDK; see base/README.md)

Bump fm1-base: `git -C base fetch && git -C base checkout <commit> && git submodule update --recursive && git add base`.
