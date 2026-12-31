# `rc_bridge` round-trip validation harness (no RIC, no SCTP)

`test_rc_roundtrip.cpp` builds a spec-shaped E2SM-RC Style 2 / Action 6
`ControlHeader-Format1` + `ControlMessage-Format1` using rc_e2sm's own real
ASN.1c types (the same tree `rc_bridge.cpp` itself links against), encodes
them with Aligned PER, and decodes them back through the public
`rc_bridge.h` API — entirely in-process, no RIC/xApp/SCTP involved.

## Why this exists instead of a live test against the real RIC

The only ready-made live sender in `test_ric/oran-sc-ric`
(`xApps/python/simple_rc_xapp.py`) hand-rolls its `RICcontrolRequest` E2AP
envelope byte-by-byte instead of using an ASN.1 library. Captured live
(2026-08-25): those bytes **do not decode as valid Aligned PER at all** —
`e2ap_handle_sctp_data`'s `asn_decode()` fails immediately (`consumed=0`).
This is a third-party bug in that script, not fixed here (same spirit as
the `asn1tools` Aligned-PER bug already fixed for E2SM-KPM, but this time
there is no compiled E2AP ASN.1 module for `asn1tools` in that repo at all
to build a correct request from — fixing it would mean either sourcing/
compiling one or hand-writing correct PER bytes, both bigger side quests).

This harness sidesteps that entirely: it proves `rc_bridge_decode_control_
request`'s own recursive-descent logic is correct against a genuinely
well-formed message, independent of whether any particular third-party
sender can currently produce one.

## A second real bug found along the way (in our own freshly-built asn1c fork)

The `RANParameter` tree this harness builds mirrors
`send_control_request_style_2_action_6`'s shape (`e2sm_rc_module.py`)
exactly — **except** it omits the S-NSSAI sub-structure (`ranParameter-ID`
8, a `Structure` nested one level inside the Member `Structure`). With it
included, `asn_encode_to_buffer()` on the full message fails
(`failed_type="ranP-List"`) even though `asn_check_constraints()` passes
cleanly. Bisected (2026-08-25): reproduces with a trivial two-leaf
`Structure`-in-`Structure` substituted for the real S-NSSAI content, and
disappears entirely one level shallower. This looks like a real bug in the
`mouse07410/asn1c` fork's Aligned PER encoder for a `Structure` nested
inside a `Structure` at that depth inside an extensible outer `CHOICE`.
**Not worked around here** — `rc_bridge` only ever needs to *decode* this
shape (produced by Python/`asn1tools` on the real RIC/xApp side, a
different codebase entirely), never encode it, so the bug doesn't affect
the production decode path. Worth knowing if this fork is ever used to
encode (not just decode) a similarly-shaped nested `RANParameter` tree in
the future.

## Build

Build `libe2sim_rc.so` first (once), same as `rc_bridge/CMakeLists.txt`:

```sh
E2SIM=$HOME/sim-e2-interface-oran/e2sim
cmake -S $E2SIM/e2sm_examples/rc_e2sm/bridge -B $E2SIM/e2sm_examples/rc_e2sm/bridge/build \
  && cmake --build $E2SIM/e2sm_examples/rc_e2sm/bridge/build -j$(nproc)
```

Then the harness itself. It links the RC ASN1c `.c` sources **directly**
(not against `libe2sim_rc.so`), because that library is built with hidden
symbol visibility (see `rc_bridge.h`) and only exports the plain
`rc_bridge_*` functions — this harness needs the real ASN.1 types to build
its own test fixtures, so needs its own private copy of the ASN.1 runtime.
The `.c` files must be compiled with a C compiler (`gcc`), not C++ (`g++`
on them directly fails with `-fpermissive`-class errors) — CMake normally
does this split automatically per source-file extension; doing it by hand
here needs two passes:

```sh
E2SIM=$HOME/sim-e2-interface-oran/e2sim
cd $E2SIM/e2sm_examples/rc_e2sm/bridge/test
mkdir -p objs
for f in $E2SIM/e2sm_examples/rc_e2sm/src/ASN1c/*.c; do
  gcc -c -O0 -std=c11 -I$E2SIM/e2sm_examples/rc_e2sm/src/ASN1c -o "objs/$(basename "$f" .c).o" "$f"
done
g++ -std=c++17 -O0 -o test_rc_roundtrip test_rc_roundtrip.cpp ../rc_bridge.cpp objs/*.o \
  -I$E2SIM/e2sm_examples/rc_e2sm/src/ASN1c -I$E2SIM/e2sm_examples/rc_e2sm/bridge
```

(No `-D ASN_DISABLE_OER_SUPPORT` here, unlike Simu5G's `makefrag` for the
*main* `e2sim` ASN1c tree — this freshly-generated tree has full OER
support built in; passing that flag anyway breaks the build, since other
generated headers still reference OER-only types unconditionally.)

## Run

```sh
./test_rc_roundtrip
```

No RIC/docker needed. Prints the encoded lengths and the decoded values
next to the expected ones, and a final `PASS`/`FAIL`.

**Validated successfully 2026-08-25:** `macNodeId=2049`, `min=10`, `max=30`,
`dedicated=100` — all round-tripped exactly.
