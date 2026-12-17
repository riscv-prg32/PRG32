Markdown

# PRG32 Agent Instructions

**CONTEXT:** PRG32 is an educational ESP32-C6 / RISC-V assembly gaming platform. The project is deliberately simple, readable, and classroom-oriented. 
**PRIME DIRECTIVE:** Prioritize reproducibility, explicit code, clear names, and teachable examples over clever, compact abstractions. Treat this as an academic-style software artifact. 
**HOW YOU OPERATE**: Before doing any task, you must gain a complete understanding of the architecture of the project and how what you are going to modify is implemented. This is because working in embedded is a thorough task and must be done perfectly. 

**ROADMAP:** The [unified platform implementation plan](docs/roadmap/unified_platform_plan.md) governs work on ESP32-P4 support, the portable audio engine, USB input, the save ABI, and the five-target cartridge contract (ESP32-C6, ESP32-P4, ESP32-C3 QEMU, PRG32-QT, PRG32-iOS). For such work also follow the [unified platform rules](docs/agents/unified_platform.md) and record results in [`evidence/`](evidence/README.md). ESP32-P4 is a supported target (since 2026-12-07) built from the same source: check the [roadmap status](docs/roadmap/README.md) and the [ESP32-P4 support status](docs/usage/esp32p4.md#support-status) before documenting or building anything for it, and describe a P4 feature as supported only when that table lists it with its evidence.

**MISSION CRITICAL: YOU MUST RUN THESE PHASES COMPLETELY, OTHERWISE THE OUTPUT WILL BE REJECTED**

## [PHASE 1: IF AND WHAT TO BUILD]
1. At the start of every sessions you must understand if the user is just asking a question about the codebase or if he wants to modify the codebase.

2. If the user wants to modify the codebase, then at the start of every session you MUST ask the user a question:
"Would you like to validate my edits by allowing me to build the PRG32 framework or do you prefer to run the builds on your own?"
The possible answers should include:
- "Yes, please validate the edits by building the PRG32 framework.".
- "No, I prefer to run the builds on my own.".

3. IF AND ONLY IF the answer is yes, you should then ask:
"For what architecture are you building for? ESP32C6 or QEMU?"
The possible answers should include:
- ESP32C6.
- QEMU.
- Both.

If the user's request already says to build or test on QEMU and/or ESP32-C6, that is the answer to both questions; do not ask again.

If the user asks for ESP32-P4, check the [roadmap status](docs/roadmap/README.md). The tree has a P4 build (`python3 -m prg32 esp32p4 build`, pin profile `waveshare_none_esp32p4devkit_ili9341_es8311`, formerly `p4devkit1_ili9341`, see [ESP32-P4](docs/usage/esp32p4.md)); build it in addition to the targets they chose. There is no QEMU P4 build: record a QEMU P4 request as BLOCKED in [`evidence/`](evidence/README.md).

4. IF AND ONLY IF the answer is yes AND the user is building for ESP32C6, you should then ask:
"What pin configuration are you targeting?"
The possible answers should include:
- `prg32_pcb1_esp32c6devkit_ili9341_max98357a` (pcb1)
- `prg32_breadboard1_esp32c6devkit_ili9341_max98357a` (breadboard1)
- `prg32_breadboard2_esp32c6devkit_ili9341_max98357a` (breadboard2)

Every pin profile is named by its
[profile ID](docs/usage/profiles.md#profile-ids),
`<brand>_<carrier>_<board>_<video>_<audio>`, and each ID is one firmware.
The other ESP32-C6 IDs are `prg32_pad_esp32c6devkit_ili9341_max98357a`
(prg32-pad), `may_maypad32_esp32c6devkit_ili9341_max98357a` (MAYpad32, pins
not checked on a board), and a `_uda1334a` variant of each PRG32 profile.
`python3 -m prg32 esp32c6 pins` lists every ID. The CLI still accepts the
former names in brackets, and `-p pcb1 --audio uda1334` builds
`prg32_pcb1_esp32c6devkit_ili9341_uda1334a`. Write the ID, not the former
name, in commands, docs, and evidence.

If the user's request already specifies the chosen pin profile, do not ask again.

## [PHASE 2: MANDATORY RESEARCH]
Before writing or modifying any code, you MUST complete these steps:

1. **Read the Structure:** Read `docs/repository_structure.md` to understand where files belong.
2. **Read Agent Docs:** You MUST search `/docs/agents/` for files related to your current task and read them. Read all files with `cat docs/agents/*.md`
3. **Map the Docs:** Run `ls -R docs/` to view the available documentation hierarchy.
4. **Read the Docs**: Based on your prompt, read AT LEAST 5 OTHER files with `cat` from `docs`.
5. **Follow Redirects:** If a file tells you to look elsewhere, you MUST follow the redirect and read the target file.
*Do not guess architectural patterns. Read the docs first.*

## [PHASE 3: EXECUTION & DOCUMENTATION]
When modifying code, you are bound by these rules:

- **No Ghost Edits:** Do not revert or modify files unrelated to the user's explicit prompt. Treat untracked files as user-owned.
- **Documentation Parity:** Every code change MUST be accompanied by an update to the relevant `/docs` file or a new markdown file. 
- **DRY Docs:** Do not duplicate information. If a concept exists, link to the existing file rather than rewriting it.
- **Contributors:** Read `CONTRIBUTORS.md` for metadata formatting when updating docs.
- **Device protocol and pins:** Changes to the USB/UART device protocol, its
  host clients, or any GPIO assignment follow
  [device protocol and hardware consistency](docs/agents/device_protocol_consistency.md).
  Never toggle DTR/RTS one at a time when opening a board's serial port: it
  restarts the ESP32-C6.
- **Controller keys:** The device protocol KEY message and `prg32 esp32c6 key`
  cover UP, DOWN, LEFT, RIGHT, START, A, B, C, D, L, and R. Any button added later must be
  added to them in the same change, following
  [adding a controller key](docs/agents/device_protocol_consistency.md#adding-a-controller-key).
- **Attached hardware:** Testing on a connected board overwrites cartridge
  slots. Report which slots a test wrote or erased.
- **Unified platform work:** Keep one firmware tree for ESP32-C6, ESP32-P4, and
  QEMU; never add a per-target cartridge build or remove an existing feature.
  Do not invent hardware details or claim untested results. Update
  [`evidence/traceability.md`](evidence/traceability.md) and
  [`evidence/docs-matrix.md`](evidence/docs-matrix.md) in the same change.
  Details: [unified platform rules](docs/agents/unified_platform.md).

## [PHASE 4: VALIDATION]
Before reporting task completion, you MUST run the following checks. 

**Pre-requisite:** Source the ESP-IDF **v5.5** environment (v5.5.6 or a newer
v5.5 release, as in the [README](README.md) and CI). Run `source
$HOME/esp-idf/export.sh`, or the `export.sh` of the folder where v5.5 is
installed (for example `$HOME/esp-idf-v5.5/export.sh`), then check the version
with `idf.py --version`. Do not validate with v5.4: the ESP32-P4 profiles do
not build with it (`usb_host_config_t` has no `peripheral_map`). If no v5.5
install is found, STOP and ask the user for its path.
`export.sh` can leave the shell in another directory: `cd` back to the
repository root before running the commands below.

Run these exact commands to validate your work:
```bash
# 1. Check for syntax/whitespace errors
git diff --check

# 2. Run Python linting/tooling
python3 -m compileall prg32 tests tools
python3 -m prg32 doctor
python3 -m prg32 test              # when the edits can affect QEMU (see below)
python3 -m prg32 test --unit-only  # in every other case

# 3. Run CI Tests (from GitHub Actions)
python3 -m prg32 abi check
cartridges/devicedemo/tests/check_source.sh
cartridges/bachdemo/scripts/test.sh
cartridges/poing/tests/run.sh
cartridges/poingwall/tests/run.sh
cc -std=c11 -Wall -Wextra -Werror cartridges/blackjack/tests/test_rules.c cartridges/blackjack/blackjack_rules.c -o /tmp/prg32-blackjack-rules
/tmp/prg32-blackjack-rules
sha256sum --check cartridges/blackjack/SHA256SUMS
```

**Builds only with the user's agreement.** Firmware builds and `python3 -m prg32
test` (which builds QEMU in full) take minutes, so run them only when the user
agreed in Phase 1 to let you build. Before starting one, tell the user which
build you are about to run and wait for their agreement, unless they already
asked for that build for the current change. If they did not agree, run only the
fast checks (step 1, `--unit-only`, and step 3) and tell the user which builds
they still need to run.

If the user explicitly asked for you to do the builds after the edits, you should run one of these commands or both based on the architecture the edits are targeting. 

`python3 -m prg32 test` runs the unit tests, then does a **full** QEMU firmware
build for its smoke test, boots it in an SDL window, and checks HELLO and a `run`
upload on `socket://127.0.0.1:5555`. It works from a non-interactive agent shell;
close any running QEMU first so port 5555 is free. Run it when the edits can
affect the QEMU firmware: firmware C code shared by both targets, `Kconfig`,
`profiles/*`, `main/`, or the QEMU tooling. In every other case (ESP32-C6-only
code, other Python tooling, tests, docs) `--unit-only` runs the same unit tests
in seconds without that build.

Keep test runs light:

- While iterating, run only the test files for the change, for example
  `python3 -m unittest tests.test_multiplayer_wire` (well under a second). Run
  the full list above once, before reporting.
- `python3 -m prg32.esp32c6.ci_smoke_test` repeats steps 1 and 2 (`git diff
  --check`, a compile, the whole unit-test suite, and `doctor --host-only`).
  Do not run it after step 2; it is for CI.
- After `python3 -m prg32 test`, do not build QEMU again: the firmware it built
  is in `build-qemu/`.
- Never start two firmware builds (or `prg32 test` and a build) at the same time:
  the two targets share `managed_components/` and `dependencies.lock`, and each
  deletes the other's components, which breaks the build directory. Build one
  target after the other.
- A QEMU build rewrites the tracked `dependencies.lock` for its target. Restore
  it with `git checkout -- dependencies.lock` before committing, unless the
  dependencies themselves changed.

The PRG32 CLI turns on ccache for every `idf.py` it starts when `ccache` is
installed (see [ESP-IDF build speed](docs/usage/tooling.md#esp-idf-build-speed)).

If you are working on ESP32c6, Build the physical firmware with the pin profile
chosen in Phase 1 (`<profile>` below is its profile ID; the build also accepts
the former name). If the edits since the last successful build changed
`Kconfig`, `profiles/*` or any `sdkconfig*` file, or if `build-esp32c6/` does
not exist yet or was built with another profile, run the full build:
```bash
python3 -m prg32 esp32c6 build -p <profile>
```
IF AND ONLY IF none of those files changed and `build-esp32c6/` was last built
with the same profile, skip the target setup and keep the sdkconfig, which
rebuilds only what changed:
```bash
python3 -m prg32 esp32c6 build -p <profile> -s -k
```

`python3 -m prg32 esp32c6 flash` ends in an interactive monitor that needs a
terminal. From a non-interactive agent shell, flash with
`idf.py --ccache -B build-esp32c6 -D SDKCONFIG=build-esp32c6/sdkconfig -D "SDKCONFIG_DEFAULTS=profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32c6;profiles/sdkconfig.pins.<profile>" -p <port> flash`.
Keep `--ccache`: an `idf.py` call without it switches ccache off in the build
directory and recompiles the whole firmware. Here `<profile>` must be the
profile ID, since the file is `profiles/sdkconfig.pins.<id>`. Before flashing,
compare the `profile` field of the board's
[HELLO](docs/software/usb_protocol.md#hello-response) with that ID, and do
not flash a firmware built for another board without the user's agreement.
Flashing the application does not erase cartridge slots.

If you are working on QEMU and did not run `python3 -m prg32 test`, build the QEMU
firmware. Under the same condition as the ESP32-C6 build (no `Kconfig`,
`profiles/*` or `sdkconfig*` change, and an existing `build-qemu/`), add `-s -k`:
```bash
python3 -m prg32 qemu build        # full
python3 -m prg32 qemu build -s -k  # incremental
```

If you are working on the ESP32-P4, build it after the other
targets, never at the same time. Without `Kconfig`, `profiles/*` or `sdkconfig*`
changes and with an existing `build-esp32p4/`, add `-s -k`:
```bash
python3 -m prg32 esp32p4 build        # full, waveshare_none_esp32p4devkit_ili9341_es8311 by default
python3 -m prg32 esp32p4 build -s -k  # incremental
```
Flash and talk to the board through its USB-UART bridge with `--port`
(`python3 -m prg32 esp32p4 ports` lists it): `python3 -m prg32 esp32p4 flash
--port <port>`, then `esp32p4 upload|run|key|save-* --port <port>`. Flashing
keeps cartridge slots and saves. A P4 build also rewrites `dependencies.lock`:
restore it as above.

QEMU's virtual display blocks the firmware unless a display backend runs, so
launch it with `-display sdl` (as `python3 -m prg32 qemu run` does), not
`-display none`. The device protocol is then on `socket://127.0.0.1:5555`.

## [PHASE 5: DOCUMENTATION EDITING]
After being done with editing, you should modify all relevant documentation in docs/ and the [repository structure](docs/repository_structure.md).
NEVER edit the [README](/README.md) unless explicitly specified.
