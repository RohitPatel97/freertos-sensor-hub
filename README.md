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

## Compare polling with queued DMA

Build the host simulator, then run
`python3 tools/uart_bench.py --sim build/sensor_hub_sim > build/uart.json`.
The report reuses each ten-second simulator workload for both senders.
It models 8N1 wire service, the 60 ms polling timeout and three DMA slots.
Inspect `trace` for latency and drops. Modeled polling duration excludes
other tasks. It cannot establish CPU usage or acquisition jitter.

Use the [target build](target/stm32f401re/README.md) with `-DHUB_UART_DMA=OFF`
and `ON` at MinSizeRel. With the watchdog off, this Arm GNU 13.2.Rel1 build
used 37,176 and 39,616 RAM bytes respectively, including both snapshot buffers.
Blocking remains the default. DMA copies into a free slot before publication.
The head stays reserved through USART transmit completion. Full queues reject
the newest message. Errors and transfers older than 300 ms are aborted on the
next submission before reuse. DMA telemetry counts submissions. Check
`tx_drops` for later failures. USART2 uses DMA1 stream 6, channel 4 per
[ST RM0368, table 28](https://www.st.com/resource/en/reference_manual/dm00096844-stm32f401xbc-and-stm32f401xe-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=170).

### Physical comparison protocol

For each sender use default settings, then `-DHUB_BENCH_SLOW=ON` (38,400
baud) and separately `-DHUB_BENCH_LOSS=ON` (400 missing sensor reads).
Reset between runs. Halt each 11 seconds after acquisition starts. With
debug symbols available, save the raw snapshots in GDB.

```text
dump binary memory bench.bin &hub_bench (&hub_bench + 1)
dump binary memory stacks.bin &hub_stack_high_water_words (&hub_stack_high_water_words + 1)
```

Run `python3 tools/uart_bench.py --board bench.bin stacks.bin`.
Jitter is the absolute deviation of the first 999 intervals from 10,000 µs.
A miss is acquisition work taking at least one period. Timer overruns are
separate. Busy and submit-to-finish durations use the first 100 transfer
attempts, including timeouts. Counters run until halt. Telemetry task cycles
include interrupts during that task and exclude ISR work during other tasks.
Stack minima use 4-byte words in acquisition, processing, telemetry and health
order. Keep the same halt time, clock, compiler and probes across runs.
