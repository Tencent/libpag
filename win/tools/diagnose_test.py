# Copyright (C) 2026 Tencent. All rights reserved.

"""Runs a Windows test under ProcDump without hiding failures or hangs."""

import argparse
import os
from pathlib import Path
import queue
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time


def ReadOutput(stream, output):
    """Normalizes ProcDump's UTF-16 ASCII and the test's UTF-8 output from their shared pipe."""
    for line in iter(stream.readline, b""):
        output.put(line.replace(b"\x00", b"").decode("utf-8", errors="replace"))
    output.put(None)


def CaptureTimeout(procdump, processId, directory, log):
    dump = directory / "timeout.dmp"
    command = [procdump, "-accepteula", "-ma", str(processId), str(dump)]
    try:
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        text = result.stdout.replace(b"\x00", b"").decode("utf-8", errors="replace")
    except subprocess.TimeoutExpired:
        text = "Timeout dump collection exceeded 120 seconds.\n"
    log.write(text)
    log.flush()
    print(text, end="", flush=True)
    if not dump.is_file() or dump.stat().st_size == 0 or "Dump 1 complete:" not in text:
        log.write("Timeout dump collection failed.\n")
        log.flush()
        print("Timeout dump collection failed.", flush=True)


def Main():
    # Test output is UTF-8 while CI consoles use a legacy code page; force UTF-8 on both streams.
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dump-dir", required=True)
    parser.add_argument("--timeout", type=int, default=900)
    parser.add_argument("executable")
    parser.add_argument("arguments", nargs=argparse.REMAINDER)
    options = parser.parse_args()
    if options.timeout <= 0:
        parser.error("--timeout must be positive")
    procdump = shutil.which("procdump64.exe") or shutil.which("procdump.exe")
    if procdump is None:
        parser.error("ProcDump is not available on PATH")
    executable = Path(options.executable).resolve(strict=True)
    root = Path(options.dump_dir).resolve()
    root.mkdir(parents=True, exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix=executable.stem + "-", dir=root))
    shutil.copy2(executable, directory / executable.name)
    symbols = executable.with_suffix(".pdb")
    if not symbols.is_file():
        parser.error("Test PDB is missing: " + str(symbols))
    shutil.copy2(symbols, directory / symbols.name)
    environment = os.environ.copy()
    environment["GTEST_CATCH_EXCEPTIONS"] = "0"
    command = [procdump, "-accepteula", "-ma", "-e", "-x", str(directory), str(executable)]
    command.extend(options.arguments)
    processId = None
    testResult = None
    timedOut = False
    started = time.monotonic()
    with (directory / "process.log").open("w", encoding="utf-8") as log:
        monitor = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   env=environment)
        output = queue.Queue()
        reader = threading.Thread(target=ReadOutput, args=(monitor.stdout, output), daemon=True)
        reader.start()
        try:
            while True:
                remaining = options.timeout - (time.monotonic() - started)
                if remaining <= 0:
                    timedOut = True
                    print("Test exceeded", options.timeout, "seconds; capturing its hang.", flush=True)
                    log.write("Test timed out after " + str(options.timeout) + " seconds.\n")
                    if processId is not None:
                        CaptureTimeout(procdump, processId, directory, log)
                    else:
                        print("ProcDump did not report a test PID.", flush=True)
                    break
                try:
                    line = output.get(timeout=min(1, remaining))
                except queue.Empty:
                    if monitor.poll() is not None:
                        break
                    continue
                if line is None:
                    monitor.wait(timeout=30)
                    break
                print(line, end="", flush=True)
                log.write(line)
                log.flush()
                match = re.search(r"^Process:\s+.*\((\d+)\)", line)
                if match is not None:
                    processId = int(match.group(1))
                match = re.search(r"Process Exit:\s+PID (\d+), Exit Code 0x([0-9a-fA-F]+)", line)
                if match is not None and int(match.group(1)) == processId:
                    testResult = int(match.group(2), 16)
        finally:
            if monitor.poll() is None:
                if processId is not None and testResult is None:
                    subprocess.run(["taskkill.exe", "/PID", str(processId), "/T", "/F"],
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30)
                monitor.kill()
            monitor.wait(timeout=30)
            reader.join(timeout=5)
            if not reader.is_alive():
                monitor.stdout.close()
    if timedOut:
        return 124
    if any(directory.glob("*.dmp")):
        print("ProcDump captured an exception; failing this run.", flush=True)
        return 1
    if testResult is None:
        print("ProcDump did not report the test exit code.", flush=True)
        return 1
    print("Test exit code: 0x" + format(testResult, "08x"), flush=True)
    if testResult != 0 or monitor.returncode != 0:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(Main())
