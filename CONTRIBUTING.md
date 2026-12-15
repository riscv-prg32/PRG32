# Contributing to PRG32

PRG32 is an educational and academic-style project. Contributions should be
small, reproducible, clearly explained, and useful in a classroom setting.

This guide is written for students first, but the same rules apply to every
contributor.

## Student Workflow

1. Pick one clear goal.
2. Create a branch from `main`.
3. Make the smallest change that proves the idea.
4. Update docs or labs when behavior, commands, paths, or APIs change.
5. Run the validation checklist.
6. Open a pull request with a short reflection on what you learned.

Branch name examples:

```bash
git checkout -b lab/input-debug-overlay
git checkout -b game/asteroids-collision
git checkout -b docs/cartridge-workflow-notes
```

## Academic Contribution Format

Use this structure in pull request descriptions and course submissions:

```text
Context:
- What problem or learning objective does this change address?

Method:
- What files changed?
- What design choices or constraints mattered?

Validation:
- What commands did you run?
- What did you observe on QEMU or hardware?

Reflection:
- What limitation remains?
- What would you improve next?
```

## Validation Checklist

Run these checks before opening a pull request:

```bash
python3 -m compileall prg32 tests tools
python3 -m prg32 doctor
python3 -m prg32 test
```

Then verify that the project is building correctly:

```bash
python3 -m prg32 qemu build && python3 -m prg32 qemu run
python3 -m prg32 esp32c6 build && python3 -m prg32 esp32c6 flash
```


## Coding Guidelines

- Keep the educational style: explicit names, simple control flow, and readable
  examples are better than clever abstractions.
- Preserve public naming: C functions use `prg32_*`, constants use `PRG32_*`.
- Keep `main` as a minimal resident firmware app unless the task explicitly
  changes the default firmware behavior.
- Keep example games in `examples/games`; do not move them into the default app.
- Keep focused rendering demonstrations in `examples/features`.
- Keep generated files, local databases, build outputs, and `.prg32` cartridges out of commits.
- Keep docs in sync when commands, paths, APIs, examples, or lab flows change.

## Assembly Guidelines

Assembly examples are teaching material. They should be verbose enough that a
new student can trace them by hand.

- Start RISC-V example files with `.option norelax`.
- Export game-specific symbols such as `pong_graphics_init`.
- Save and restore `ra` before calling C helpers.
- Keep the stack 16-byte aligned around C calls.
- Use `t0` to `t6` for temporary values that do not survive C calls.
- Save and restore `s0` to `s11` if you use them.
- Avoid assuming `a` or `t` registers survive a function call.

## C Example Guidelines

C examples are teaching material for programming classes. Keep them direct,
small, and comparable with the matching assembly examples.

- Export `<name>_c_init`, `<name>_c_update`, and `<name>_c_draw`.
- Keep state in simple globals or small structs.
- Prefer the PRG32 API in `prg32.h` over standard-library calls.
- Avoid heap allocation in examples unless a lab explicitly teaches it.
- Update `examples/games/README.md` when adding or renaming C examples.

## Pull Request Process

1. Keep the pull request focused.
2. Explain the student-visible result.
3. Include validation commands and outcomes.
4. Add screenshots for display or graphics changes.
5. Request review only after the local checklist is done.

Good pull request title examples:

- `Add register tracing lab checkpoint`
- `Fix cartridge partition parsing test`
- `Document PlatformIO ESP32-C6 setup`

## Academic Integrity

Students may use PRG32 examples, course notes, and instructor feedback, but they
must understand and explain the submitted work. If AI tools or external code
were used, note that in the reflection and describe what was changed.

## Contributor Attribution

Keep contributor names consistent across project metadata files. If you add a
contributor, update:

- `CONTRIBUTORS.md`
- the README contributor section
- `CITATION.cff` when authorship metadata changes
- the firmware colophon (`about_menu()` in `components/prg32/prg32_system.c`)
  and its screenshot `assets/screenshots/prg32_menu_about.png`

Current named contributors:

- Raffaele Montella - UniParthenope - academic supervisor / project lead
- Simone Boscaglia - UniParthenope - BSc in Computer Science student
- Ivan Cafiero - UniParthenope - BSc in Computer Science student
- Dario Caramiello - UniParthenope - MSc in Computer Science student
- Giuseppe Coviello - core team (bounded random-number ABI and examples, `prg32_debug()` cartridge debug output, `prg32_sd_eof()`, Ctrl and Alt on typed keys)
