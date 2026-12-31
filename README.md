# YT-Converter

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![C++](https://img.shields.io/badge/C%2B%2B-17-blue.svg)](https://en.cppreference.com/w/cpp/17)
[![CMake](https://img.shields.io/badge/CMake-3.16%2B-064F8C.svg)](https://cmake.org/)
[![Platform](https://img.shields.io/badge/Platform-Linux%20%7C%20macOS-lightgrey.svg)](#)

Local C++17 CLI and optional localhost REST API that convert a single YouTube video to `mp3`, `mp4`, or `wav` by running `yt-dlp` and `ffmpeg` as separate processes (no shell). There is no web UI, database, or public service.

**This is a personal, loopback tool.** You are responsible for YouTube Terms of Service and copyright. Public Internet deployment is out of scope until you have legal review, authentication, quotas, and isolation that this repository does not provide.

## Features

- CLI (`yt2mp3-cli`) and localhost API (`yt2mp3-api`)
- Strict YouTube URL parsing (`watch`, `youtu.be`, `shorts`, `embed`, `live`)
- Video IDs used in paths must match `^[A-Za-z0-9_-]{11}$`
- yt-dlp is always invoked with a reconstructed `watch?v=` URL and `--no-playlist`
- Temporary files live under a configured output root and are deleted after success or failure
- Environment-based configuration; remote bind requires an API key
- Unit tests with fake `yt-dlp` / `ffmpeg` binaries (no network)

## Prerequisites

| Requirement | Version | Notes |
|---|---|---|
| C++ compiler | C++17 | GCC, Clang |
| CMake | 3.16+ | 3.30+ policy CMP0167 is guarded |
| yt-dlp | latest | Required at runtime |
| ffmpeg | 4+ | Required at runtime |
| cpprestsdk | 2.10+ | Required only to build the API |
| Boost, OpenSSL | as needed by cpprestsdk | API only |
| GoogleTest | 1.15+ | Fetched automatically when `-DBUILD_TESTS=ON` |

### Linux (Debian/Ubuntu)

```sh
sudo apt-get install build-essential cmake libboost-all-dev libcpprest-dev libssl-dev ffmpeg
pip install yt-dlp
```

### macOS

```sh
brew install cmake boost cpprestsdk openssl yt-dlp ffmpeg
```

Windows: the CLI is compile-checked on MSVC in CI (`windows-cli` job, `BUILD_API=OFF`). The API
(its request gate is POSIX-only), the shell-script test fakes, and the full test suite are not
supported on Windows; use WSL2 for full functionality and testing. Runtime behavior of the
Windows process and file-lock paths should still be treated as unverified.

## Build

```sh
git clone https://github.com/NovrusShehaj/YT-Converter.git
cd YT-Converter
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Binaries land in `build/yt2mp3-cli` and `build/yt2mp3-api`. `BUILD_API` defaults to `ON`, and an
API build fails at configure time when cpprestsdk is missing instead of silently dropping the API.
For a CLI-only build, pass `-DBUILD_API=OFF` explicitly.

```sh
./build/yt2mp3-cli --help
./build/yt2mp3-cli --version
```

## CLI

```sh
./build/yt2mp3-cli [options] <URL> [format]
```

Examples:

```sh
./build/yt2mp3-cli "https://www.youtube.com/watch?v=dQw4w9WgXcQ" mp3
./build/yt2mp3-cli --output-dir ./output --format wav "https://youtu.be/dQw4w9WgXcQ"
./build/yt2mp3-cli --force --no-unicode "https://www.youtube.com/shorts/dQw4w9WgXcQ" mp4
```

| Flag | Purpose |
|---|---|
| `--help`, `--version` | Usage and `1.0.0` |
| `--output-dir DIR` | Finished files go here (default `./output`) |
| `--format FMT` | `mp3`, `mp4`, or `wav` |
| `--quality N` | Max mp4 height (default 1080) |
| `--mp3-bitrate RATE` | MP3 bitrate: `128k`, `160k`, `192k`, `256k`, `320k` (default 192k) |
| `--force` | Re-encode and replace `<id>.<fmt>` (a fresh cached source is allowed) |
| `--refresh` | Download a new source, then replace `<id>.<fmt>` |
| `--no-unicode` | ASCII status markers |
| `-v` / `-q` | Debug or errors-only logging |

Exit codes: `0` success, `2` validation, `3` missing tools or invalid environment configuration, `4` download, `5` convert, `130` canceled.

Finished files are `<output-dir>/<id>.<fmt>`. The absolute path is printed on success.

### Conversion settings

| Format | Tooling | Notes |
|---|---|---|
| MP3 | audio-only selector then ffmpeg `libmp3lame` | 44100 Hz, stereo, 192 kbps by default (`YTCONV_MP3_BITRATE`) |
| WAV | audio-only selector then ffmpeg `pcm_s16le` | 44100 Hz, stereo |
| MP4 | height-capped video+audio merge, max height 1080 | ffmpeg `-c copy`; remux skipped if already mp4 |

ffmpeg always gets `-y -nostdin -hide_banner -loglevel error`. With `YTCONV_STREAMING_PIPE=1` on
POSIX, MP3/WAV work is streamed from yt-dlp into ffmpeg when no cached source exists; MP4 still
uses a cached source file.

## Localhost API

The API binds `127.0.0.1:8080` by default. It will not start without `YTCONV_API_KEY` or `--allow-unauthenticated-localhost`. It refuses `0.0.0.0` / `::` unless `YTCONV_ALLOW_REMOTE=1` **and** an API key is set.

```sh
YTCONV_ALLOW_UNAUTHENTICATED_LOCALHOST=1 ./build/yt2mp3-api
```

```sh
curl -sS -X POST http://127.0.0.1:8080/v1/conversions \
  -H 'Content-Type: application/json' \
  -d '{"url":"https://www.youtube.com/watch?v=dQw4w9WgXcQ","format":"mp3"}'
```

First request for a new video returns 202 `queued`:

```json
{
  "status": "queued",
  "error_code": "ok",
  "job_id": "dQw4w9WgXcQ-mp3-1a2b3c4d5e6f7081",
  "status_url": "/v1/jobs/dQw4w9WgXcQ-mp3-1a2b3c4d5e6f7081"
}
```

Poll the status URL or check the output file. When the output already exists and `reuse_completed` is enabled, the API returns 200 with `reused: true`:

```json
{
  "status": "success",
  "error_code": "ok",
  "message": "Reused existing output",
  "output_path": "/abs/path/output/dQw4w9WgXcQ.mp3",
  "job_id": "dQw4w9WgXcQ-mp3",
  "reused": true
}
```

The response is JSON with an absolute `output_path`. Bytes are not streamed. There is no unauthenticated static file server.

| Method | Path | Result |
|---|---|---|
| POST | `/v1/conversions` | Convert (JSON `url`, `format`) → 202 queued or 200 reused |
| GET | `/v1/jobs/{job_id}` | Job status |
| DELETE | `/v1/jobs/{job_id}` | Cancel job |
| GET | `/v1/conversions` | 405 |
| GET | `/v1/healthz` | Process up |
| GET | `/v1/readyz` | Tools + writable output (cached 60s) |
| GET | `/v1/metrics` | Loopback only |
| GET | `/` | 404 |

If `YTCONV_API_KEY` is set, send `X-Api-Key`. HTTP codes actually produced: 200, 202, 400, 401, 404, 405, 409, 500, 503, 504, 507.

`YTCONV_SYNC_CONVERSIONS=1` keeps the old `200`-on-completion response, but runs through the same bounded queue as async mode. Leave it unset so `POST` returns `202` and the work runs on the queue. `GET /v1/healthz` is the high-frequency probe. `GET /v1/readyz` checks tools at most once per `YTCONV_READY_TTL_SEC` (default 60).

See [docs/API.md](docs/API.md).

## Configuration

Environment variables (see `.env.example`; `.env` files are not loaded automatically):

| Variable | Default | Purpose |
|---|---|---|
| `YTCONV_BIND` | `127.0.0.1` | Listen address |
| `YTCONV_PORT` | `8080` | Listen port |
| `YTCONV_LOG_LEVEL` | `INFO` | `DEBUG`, `INFO`, `WARNING`, `ERROR`, `CRITICAL` |
| `YTCONV_LOG_FORMAT` | `text` | `text` or `json` |
| `YTCONV_OUTPUT_DIR` | `./output` | Media root |
| `YTCONV_MAX_CONCURRENT` | `2` | Operations executing at once (worker threads) |
| `YTCONV_QUEUE_DEPTH` | `8` | Queued plus running conversion operations |
| `YTCONV_MAX_ACTIVE_JOBS` | `256` | Live client jobs, including ones attached to shared work |
| `YTCONV_JOB_HISTORY_MAX` | `1024` | Retained finished jobs (oldest dropped first) |
| `YTCONV_JOB_HISTORY_TTL_SEC` | `3600` | How long a finished job stays queryable |
| `YTCONV_CHILD_TIMEOUT_SEC` | `900` | Legacy; use `YTCONV_DOWNLOAD_TIMEOUT_SEC` and `YTCONV_CONVERT_TIMEOUT_SEC` |
| `YTCONV_DOWNLOAD_TIMEOUT_SEC` | `600` | yt-dlp timeout |
| `YTCONV_CONVERT_TIMEOUT_SEC` | `300` | ffmpeg timeout |
| `YTCONV_MP3_BITRATE` | `192k` | MP3 bitrate: `128k`, `160k`, `192k`, `256k`, `320k` |
| `YTCONV_CONCURRENT_FRAGMENTS` | `4` | yt-dlp fragment concurrency |
| `YTCONV_FRAGMENT_RETRIES` | `10` | yt-dlp fragment retries |
| `YTCONV_READY_TTL_SEC` | `60` | Readiness probe cache TTL |
| `YTCONV_CACHE_DIR` | `<output>/cache/ytdlp` | yt-dlp metadata cache. A relative path is under the output root |
| `YTCONV_REUSE_COMPLETED` | `1` | `0` re-encodes even when the output exists |
| `YTCONV_SOURCE_CACHE_TTL_SEC` | `86400` | Reuse a downloaded source for this many seconds |
| `YTCONV_SOURCE_CACHE_MAX_BYTES` | `10G` | Evict oldest cached sources above this size (`0` = unlimited) |
| `YTCONV_STREAMING_PIPE` | unset | POSIX only: pipe audio downloads directly to ffmpeg; skips source-cache writes and cross-format download sharing |
| `YTCONV_YT_DLP` / `YTCONV_FFMPEG` | `yt-dlp` / `ffmpeg` | Binary paths (tests use fakes) |
| `YTCONV_API_KEY` | empty | Required for remote bind |
| `YTCONV_ALLOW_REMOTE` | unset | Must be `1` to bind all interfaces |
| `YTCONV_LOG_URLS` | unset | Log reconstructed URLs at DEBUG only |

INFO logs use `request_id` and `video_id`, not the user URL. `.env.example` and
[docs/API.md](docs/API.md#configuration) list the remaining knobs (request intake limits, file size,
height, retries).

## Docker

The image builds both binaries (an API build that cannot find cpprestsdk fails), installs the
exact shared-library packages the binaries need (derived from their `ldd` closure in the build
stage), and refuses to build if any library is unresolved or a compiler is present in the
runtime stage. The service runs as UID 10001, binds loopback by default, pins yt-dlp, and has a
`/v1/healthz` healthcheck.

```sh
docker build -t yt-converter .
mkdir -p output && sudo chown 10001:10001 output   # the container user must own the mount
docker compose up -d
curl -fsS http://127.0.0.1:8080/v1/readyz
```

A root-owned `./output` (what Docker creates when the directory is missing) makes readiness
report `Output directory is not writable`; fix the ownership rather than running as root.
`tests/container/smoke.sh IMAGE` and `tests/container/compose-smoke.sh` are the container gates
run in CI.

## Project structure

```
YT-Converter/
├── CMakeLists.txt
├── src/cli/main.cpp
├── src/api/server.cpp
├── src/api/api_app.cpp
├── src/core/converter.cpp
├── src/utils/          # validation, process, logger, config, errors
├── include/
├── tests/              # GoogleTest + fake binaries
├── docs/
└── .github/workflows/
```

## Tests

```sh
cmake -S . -B build -DBUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

Tests do not call YouTube. `tests/fakes/` records argv and writes tiny fixtures. See [docs/TESTING.md](docs/TESTING.md).

`./quick-test.sh` configures, builds, and runs `ctest`.

## Legal

Downloading YouTube media may violate YouTube's Terms of Service. This project ships as a local converter for content you are allowed to copy. Do not run it as an open converter on the public Internet.

## License

MIT. See [LICENSE](LICENSE).
