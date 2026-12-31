# Modified E2 simulator library for Simu5G

Modified version of the O-RAN SC [`sim-e2-interface`](https://github.com/o-ran-sc/sim-e2-interface) (`h-release`, E2AP v02.00). It lets the gNB simulated in Simu5G talk to a real Near-RT RIC.

This is not the official distribution. Only the changes from the original are listed below.

## What was added

- **Embeddable, non-blocking E2 API**: the library can run inside another program, such as a simulator, instead of only as a standalone process.
- **E2SM-KPM v4.00 bridge**: encodes and decodes cell metrics (Style 1) and per-UE metrics (Style 2), plus a per-DRB table. The per-DRB table is an extension of this project, not part of the standard.
- **E2SM-RC bridge**: encodes and decodes RB quota control (Style 2 / Action 6), with an extension for per-DRB quotas.
- **RIC CONTROL support**: control requests are dispatched to the application and acknowledged.
- **Command-line encoders and test programs**: used by the xApps and to validate the library without Simu5G.

## What was fixed

- Crash when a RIC subscription was rejected.
- Intermittent SCTP connection failure when the library acted as a server.
- Wrong field sizes in the E2 Setup Response.
- Build failure in the original `h-release` branch.

## Where the changes are

| Path (under `e2sim/`) | Content |
|---|---|
| `src/` | E2AP, SCTP and the embeddable API |
| `e2sm_examples/kpm_e2sm/bridge/` | E2SM-KPM bridge ([test](e2sim/e2sm_examples/kpm_e2sm/bridge/test/README.md)) |
| `e2sm_examples/rc_e2sm/bridge/` | E2SM-RC bridge ([test](e2sim/e2sm_examples/rc_e2sm/bridge/test/README.md)) |

## Build

Requires CMake, a C++17 compiler and the `libsctp` development package.

```sh
for d in e2sim e2sim/e2sm_examples/kpm_e2sm/bridge e2sim/e2sm_examples/rc_e2sm/bridge; do
  cmake -S $d -B $d/build && cmake --build $d/build -j$(nproc)
done
```

## License and credits

Developed by the O-RAN Software Community. The original source files are under the Apache License 2.0, as stated in their headers. The original authors are not responsible for the modifications in this repository.
