"""Model serial service from real simulator output, or summarize GDB snapshots."""
import argparse
import json
import math
import statistics
import struct
import subprocess
from pathlib import Path


def distribution(values):
    if not values:
        return None
    return dict(median=statistics.median(values), p99=sorted(values)[math.ceil(.99*len(values))-1],
                maximum=max(values))


def simulate(binary, workload):
    cmd = [binary, "--duration-ms", "10000"]
    if workload == "loss":
        cmd.extend(["--disconnect", "all", "--disconnect-at-ms", "3000",
                    "--reconnect-at-ms", "7000"])
    result = subprocess.run(cmd, capture_output=True, check=True, timeout=10)
    frames = result.stdout.splitlines(keepends=True)
    summary = json.loads(result.stderr)
    assert len(frames) == 100 and summary["samples_requested"] == 1000
    if workload == "loss":
        assert summary["sensor_disconnects"] > 0
    baud = 38400 if workload == "slow" else 115200
    report = {}
    for mode in ("blocking", "dma"):
        pending, busy, latency, trace = [], [], [], []
        drops = peak = 0
        for i, frame in enumerate(frames):
            arrival = (i+1)*100000
            pending = [end for end in pending if end > arrival]
            wire = math.ceil(len(frame)*10*1_000_000/baud)
            row = dict(arrival_us=arrival, size=len(frame), wire_us=wire)
            trace.append(row)
            if len(pending) == 3:
                drops += 1
                row["result"] = "queue-full"
                continue
            timeout = mode == "blocking" and wire > 60000
            drops += int(timeout)
            service = 60000 if timeout else wire
            finished = (pending[-1] if pending else arrival) + service
            pending.append(finished)
            peak = max(peak, len(pending))
            busy.append(service)
            latency.append(finished-arrival)
            row.update(result="timeout" if timeout else "sent", end_us=finished)
        report[mode] = dict(busy_us=distribution(busy), latency_us=distribution(latency),
                            peak=peak, drops=drops, trace=trace,
                            polling_us=sum(busy) if mode == "blocking" else 0)
    assert report["dma"]["peak"] <= 3
    if workload == "slow":
        assert report["blocking"]["drops"] > report["dma"]["drops"] > 0
    else:
        assert report["dma"]["drops"] == report["blocking"]["drops"] == 0
    return dict(source="C simulator + 8N1 serial service model", simulator=summary,
                baud=baud, **report)


def board(bench, stacks):
    # STM32F401 little endian uint32 fields in hub_bench.h, no padding.
    fields = struct.unpack("<1208I", bench.read_bytes())
    intervals, transfers = fields[0], fields[1003]
    if intervals != 999 or not 0 < transfers <= 100:
        raise ValueError("capture at least ten seconds after starting acquisition")
    return dict(source="board", jitter_us=distribution(fields[1:1000]),
                acquisition_misses=fields[1000], raw_peak=fields[1001], raw_drops=fields[1002],
                busy_us=distribution(fields[1004:1004+transfers]),
                latency_us=distribution(fields[1104:1104+transfers]),
                tx_peak=fields[1204], tx_drops=fields[1205], telemetry_cycles=fields[1206],
                timer_overruns=fields[1207], transfers=transfers,
                minimum_stack_words=struct.unpack("<4I", stacks.read_bytes()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--sim", type=Path)
    source.add_argument("--board", nargs=2, type=Path, metavar=("BENCH", "STACKS"))
    args = parser.parse_args()
    data = board(*args.board) if args.board else {
        mode: simulate(args.sim.resolve(), mode) for mode in ("idle", "slow", "loss")}
    print(json.dumps(data, indent=2))
