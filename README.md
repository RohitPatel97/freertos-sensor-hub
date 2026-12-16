# FreeRTOS sensor hub

Four tasks on an STM32F401RE acquire MPU6050 and BMP280 data at 100 Hz,
process it, publish the latest sample at 10 Hz over UART and supervise task
heartbeats. The host simulator runs the shared C logic with simulated sensors.

## Run and test on your computer

Requires CMake 3.20+, a C99 compiler, and Python 3.10+. Python is required when
tests are enabled, so missing tooling cannot silently skip integration checks.

```bash
cmake -S . -B build/host -DCMAKE_BUILD_TYPE=Release
cmake --build build/host --config Release --parallel
ctest --test-dir build/host -C Release --output-on-failure
./build/host/sensor_hub_sim --duration-ms 3000
```

With a Windows multi-configuration generator, use
`build/host/Release/sensor_hub_sim.exe`. Pass `-DBUILD_TESTING=OFF` when only the
C library and simulator are needed.

### Watch an outage and recovery

```bash
./build/host/sensor_hub_sim --duration-ms 2000 --disconnect mpu --disconnect-at-ms 500 --reconnect-at-ms 1000 | python tools/dashboard.py --file - --no-ansi
```

The 20 snapshots show IMU values changing to `n/a`, the debounced sensor state
becoming `OFFLINE`, and readings returning after reconnection. The barometer
continues reporting. Use `--disconnect all` to remove both sensors. The simulator
writes telemetry to stdout and a separate JSON summary to stderr.

Without a C compiler, exercise the Python tooling model:

```bash
python tools/reference_sim.py --duration-ms 1000 | python tools/dashboard.py --file - --no-ansi
python -m unittest discover -s tests -p "test_*.py" -v
```

The Python model demonstrates the protocol; compiled C simulation supplies the
driver and scheduling regression evidence. More fault options, limits, and
expected results are in [the simulator guide](docs/SIMULATOR.md).

## Why the queues differ

The acquisition task sends raw samples without blocking and counts drops when
the queue fills. Processing overwrites a single output slot so the slower UART
task can publish the latest result. Three consecutive failures mark a sensor
offline. Each invalid measurement becomes `null` immediately.

The acquisition task extends the 1 kHz tick into 64-bit uptime before converting
to microseconds. It must observe the clock at least once per 32-bit cycle.
DWT measures operation duration separately.

## Verification

On December 16, seven C groups, 12 simulator scenarios, two dashboard recovery
replays, 69 CLI rejection cases and 22 Python tests passed. Both watchdog
configurations linked and passed vector and firmware layout checks. Physical
timing, stack margins and resets still require a board.

[Target build](REFERENCE.md#build-the-stm32-firmware) · [Task deadlines](docs/ARCHITECTURE.md) ·
[Telemetry](docs/PROTOCOL.md) · [Fault options](docs/SIMULATOR.md) ·
[Stack measurements](docs/VALIDATION.md) · [MIT license](LICENSE)
