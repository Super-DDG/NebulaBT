"""Linux package and runtime checks. Reuse one build tree to catch stale cached options."""
import http.client
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from urllib.parse import urlsplit


def run(*args):
    subprocess.run(args, check=True)


def verify_server(executable, page):
    with subprocess.Popen([executable], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          text=True) as app:
        try:
            url = urlsplit(app.stdout.readline().strip())
            assert url.hostname == "127.0.0.1" and url.port
            for suffix, status in [("", 200 if page else 404), ("events", 200)]:
                connection = http.client.HTTPConnection(url.hostname, url.port, timeout=5)
                try:
                    connection.request("GET", url.path + suffix)
                    response = connection.getresponse()
                    assert response.status == status
                    if suffix:
                        assert response.getheader("Content-Type").startswith("text/event-stream")
                        assert response.readline().startswith(b"id: ")
                        assert response.readline().startswith(b"data: ")
                    elif page:
                        assert b"data-live" in response.read()
                finally:
                    connection.close()
        finally:
            app.stdin.close()
            app.wait(timeout=10)
        assert app.returncode == 0


def exercise(build, temp):
    bad = subprocess.run(["cmake", "-S", ".", "-B", build, "-DNEBULABT_PROFILE=Cor"],
                         capture_output=True, text=True)
    assert bad.returncode and "Unknown NEBULABT_PROFILE" in bad.stderr
    measurements = []
    for profile in ("Core", "Lite", "Full"):
        prefix = temp / profile
        client = temp / (profile + "-client")
        run("cmake", "-S", ".", "-B", build, "-DNEBULABT_PROFILE=" + profile)
        run("cmake", "--build", build, "--target", "nebulabt", "-j", jobs)
        # The Full package installs the CLI as well.
        if profile == "Full":
            run("cmake", "--build", build, "--target", "nebula", "-j", jobs)
        run("cmake", "--install", build, "--prefix", prefix)
        assert (prefix / "bin/nebula").exists() == (profile == "Full")
        if profile != "Full":
            # Request an unavailable component through the public CMake contract.
            probe = temp / "probe"
            probe.mkdir(exist_ok=True)
            (probe / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.16)\nproject(probe LANGUAGES CXX)\n"
                "find_package(nebulabt CONFIG REQUIRED COMPONENTS StudioUI)\n")
            missing = subprocess.run(["cmake", "-S", probe, "-B", temp / (profile + "-probe"),
                                      "-DCMAKE_PREFIX_PATH=" + str(prefix)],
                                     capture_output=True, text=True)
            assert missing.returncode and "nebulabt_FOUND" in missing.stderr, missing.stderr
        run("cmake", "-S", "tests/install_consumer", "-B", client,
            "-DCMAKE_PREFIX_PATH=" + str(prefix), "-DEXPECTED_PROFILE=" + profile,
            "-DCMAKE_BUILD_TYPE=MinSizeRel")
        run("cmake", "--build", client, "-j", jobs)
        run(client / "nebulabt_install_consumer")
        matrix = subprocess.check_output(
            [sys.executable, "benchmarks/memory_matrix.py", client / "profile_memory"], text=True)
        rows = [json.loads(line) for line in matrix.splitlines()]
        assert len(rows) == 8 and all(row["profile"] == profile for row in rows)
        measurements.extend(rows)
        print(matrix, end="", flush=True)
        device = client / "profile_device"
        run(device)
        if profile != "Core":
            verify_server(client / "profile_server", profile == "Full")
        run("strip", device)
        print(f"{profile} stripped_device_bytes={device.stat().st_size}", flush=True)

    report = os.environ.get("NEBULABT_MEMORY_REPORT")
    if report:
        Path(report).write_text("".join(json.dumps(row) + "\n" for row in measurements))


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Assertions are required")
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", "3")
    with TemporaryDirectory() as folder:
        temp = Path(folder)
        if len(sys.argv) > 1:
            out = Path(sys.argv[1])
        else:
            out = temp / "runtime"
            run("cmake", "-S", ".", "-B", out, "-DCMAKE_BUILD_TYPE=MinSizeRel",
                "-DNEBULABT_BUILD_TESTS=OFF", "-DNEBULABT_BUILD_BENCH=OFF",
                "-DNEBULABT_BUILD_EXAMPLES=OFF")
        exercise(out, temp)
