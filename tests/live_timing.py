#!/usr/bin/env python3
"""Runs one operator-supplied conversion against a running API and records timings.

Used by the manual Live integration workflow. It never chooses a video URL itself.
"""

import argparse
import json
import os
import pathlib
import sys
import time
import urllib.error
import urllib.request


def request_json(method: str, url: str, payload=None, timeout: float = 30.0):
    data = None
    headers = {}
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
        headers["Content-Type"] = "application/json"
    request = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            return response.status, json.load(response)
    except urllib.error.HTTPError as error:
        body = error.read().decode("utf-8", errors="replace")
        raise SystemExit(f"{method} {url} returned {error.code}: {body}") from error


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--base-url", default="http://127.0.0.1:8765")
    parser.add_argument("--video-url", default=os.environ.get("TEST_VIDEO_URL", ""))
    parser.add_argument("--format", default="mp3")
    parser.add_argument("--timeout-seconds", type=float, default=600.0)
    parser.add_argument("--timing-file", default="/tmp/timing.txt")
    args = parser.parse_args()

    if not args.video_url:
        print("TEST_VIDEO_URL or --video-url is required", file=sys.stderr)
        return 2
    base = args.base_url.rstrip("/")
    _, body = request_json(
        "POST", base + "/v1/conversions", {"url": args.video_url, "format": args.format}
    )
    if body.get("status") == "success" and body.get("reused"):
        job = body
    else:
        job_id = body.get("job_id")
        if not job_id:
            print(f"Conversion was not accepted: {json.dumps(body)}", file=sys.stderr)
            return 1
        deadline = time.monotonic() + args.timeout_seconds
        job = None
        while time.monotonic() < deadline:
            _, job = request_json("GET", f"{base}/v1/jobs/{job_id}")
            if job.get("status") in ("succeeded", "failed", "canceled"):
                break
            time.sleep(2)
        if not job or job.get("status") not in ("succeeded", "failed", "canceled"):
            print(f"Job {job_id} did not finish within {args.timeout_seconds}s", file=sys.stderr)
            return 1

    print(json.dumps(job, indent=2))
    if job.get("status") not in ("succeeded", "success"):
        return 1

    # Field meanings: download_ms/convert_ms are the operation's stage durations;
    # source_bytes is the downloaded source file size (not wire traffic); output_bytes is
    # the published file size. See docs/API.md "Metrics".
    lines = [
        f"download_ms={job.get('download_ms', 0)}",
        f"convert_ms={job.get('convert_ms', 0)}",
        f"source_bytes={job.get('source_bytes', job.get('bytes', 0))}",
        f"output_bytes={job.get('output_bytes', 0)}",
        f"reused={job.get('reused', False)}",
    ]
    _, metrics = request_json("GET", base + "/v1/metrics")
    for key in (
        "downloads_total",
        "download_ms_total",
        "source_bytes_downloaded",
        "encodes_total",
        "convert_ms_total",
        "bytes_written",
    ):
        lines.append(f"metrics.{key}={metrics.get(key, 0)}")
    text = "\n".join(lines) + "\n"
    pathlib.Path(args.timing_file).write_text(text, encoding="utf-8")
    print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
