# Standalone E2 Agent validation harness (h-release / E2AP v02.00)

`test_e2agent_standalone.cpp` exercises the exact same code path as Simu5G's
`E2AgentApp` (`e2sim.hpp` E2AP/SCTP + the `kpm_bridge.h` E2SM-KPM encoder) against a
real Near-RT RIC, without any OMNeT++ scaffolding. Use it to isolate e2sim/network/RIC
protocol issues from Simu5G integration issues whenever something changes in `e2sim` or
`kpm_bridge`.

This is the `h-release-paper-sdap-fixes` branch (E2AP v02.00) copy of the harness that
already existed for the `paper_sdap/e2sim` v01.00 tree — copied byte-for-byte, no source
changes needed (confirms the ported `E2Sim`/`kpm_bridge` API surface is a drop-in match).
See `E2_RIC_INTEGRATION_HANDOFF.md` (repo root of `paper_sdap`) §3.1 for full context.

## Build

Build `libe2sim_shared.so` and `libe2sim_kpm.so` first (once):

```sh
E2SIM=$HOME/sim-e2-interface-oran/e2sim
cmake -S $E2SIM -B $E2SIM/build && cmake --build $E2SIM/build -j$(nproc)
cmake -S $E2SIM/e2sm_examples/kpm_e2sm/bridge -B $E2SIM/e2sm_examples/kpm_e2sm/bridge/build \
  && cmake --build $E2SIM/e2sm_examples/kpm_e2sm/bridge/build -j$(nproc)
```

Then the harness itself:

```sh
E2SIM=$HOME/sim-e2-interface-oran/e2sim
cd $E2SIM/e2sm_examples/kpm_e2sm/bridge/test
g++ -std=c++17 -D ASN_DISABLE_OER_SUPPORT -o test_e2agent_standalone test_e2agent_standalone.cpp \
  -I$E2SIM/src/base -I$E2SIM/src/encoding -I$E2SIM/src/SCTP -I$E2SIM/src/DEF \
  -I$E2SIM/src/messagerouting -I$E2SIM/src/ASN1c \
  -I$E2SIM/e2sm_examples/kpm_e2sm/bridge \
  -L$E2SIM/build -Wl,-rpath,$E2SIM/build \
  -L$E2SIM/e2sm_examples/kpm_e2sm/bridge/build \
  -Wl,-rpath,$E2SIM/e2sm_examples/kpm_e2sm/bridge/build \
  -le2sim_shared -le2sim_kpm -lsctp
```

(The `-D ASN_DISABLE_OER_SUPPORT` matches the definition the main `CMakeLists.txt` adds
globally — needed here since we're compiling this one file directly with `g++`, not
through the project's `cmake` build.)

## Run

Requires the RIC's `e2term` reachable at `127.0.0.1:36421`:

```sh
cd $HOME/oran-sc-ric-simu5g
docker compose up -d
# give the stack a few seconds to fully come up (rtmgr_sim, submgr, e2mgr routes) --
# a Setup attempted too early can succeed at the E2AP level but get dissociated a few
# seconds later (observed once during validation; a second attempt ~10s later worked
# cleanly end-to-end). If indications stop abruptly right after Setup, just retry.
```

```sh
./test_e2agent_standalone
```

Sends an E2 Setup Request, then polls (`select()`) for RIC messages for ~30s, accepting
any RIC Subscription and sending Style 1 + Style 5 KPM Indications once per second while
subscribed. Watch `docker compose logs e2term e2mgr submgr` in parallel.

To actually exercise a real Subscription (rather than just Setup) while the harness is
running, in another terminal:

```sh
docker compose -f $HOME/oran-sc-ric-simu5g/docker-compose.yml \
  exec python_xapp_runner python3 /opt/xApps/kpm_mon_xapp.py \
  --e2_node_id gnb_001_001_00000001 --ran_func_id 2 \
  --kpm_report_style 1 --metrics DRB.UEThpDl,DRB.UEThpUl
```

(`gnb_001_001_00000001` = `gnb_<mcc>_<mnc>_<gnbId>`, matching this harness's hardcoded
PLMN `00101` / gnbId `00000001` — see `main()`. `--ran_func_id 2` matches
`kRanFunctionId` in the harness.) Ctrl-C the xApp when done; the harness keeps running
for its ~30s window regardless.

**Validated successfully end-to-end on 2026-08-06:** Setup accepted, real RIC
Subscription Request received from `kpm_mon_xapp.py` and accepted
(`requestorId=123 instanceId=1 actionId=1`), 28 rounds of Style 1 + Style 5 RIC
Indications sent over ~28s before the xApp was stopped. `rtmgr_sim`'s logs showed the
full lifecycle (`associate-ran-to-e2t` → `xapp-subscription-handle` →
`DELETE xapp-subscription-handle` → `dissociate-ran`) with no errors.
