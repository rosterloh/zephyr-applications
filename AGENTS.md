# Working in this repo

Tools come from `mise.toml`, Python packages from `uv.lock`, Zephyr and modules from `west.yml` into `deps/`.

## Run everything through mise

`mise run <task>` and `mise x -- <cmd>` activate the pinned Python and `.venv/`. Bare `west`, `python`, `pip` or `pytest` hit the wrong interpreter. Missing Python package: add it to `pyproject.toml` and `mise run sync`, never `pip install`. In a sub-shell or background job, prefix the inner command too (`nohup mise x -- west build … &`).

## Build and test

```bash
mise run app <app> [--board <qualifier>] [--sysbuild]   # → builds/<app>/
mise run agent-build <app> [...]                        # same, log in logs/<app>-build.log, prints only the tail
mise run test [--runnable] [<app>...]                   # twister on each suite's integration_platforms → twister-out/
```

- Each app's default board and allowed boards are the `case` in `mise.toml`'s `app` task; add a board there before `--board` accepts it.
- `native_sim` suites are Linux-only. The Espressif `/qemu` platforms need `mise run qemu-install` first.
- Calling `west build` directly: pass `--build-dir builds/<app>` (bare app name), never a top-level `build/`.
- CI builds and tests only the apps a PR can affect (`scripts/ci/affected-apps.sh`); anything shared (`boards/`, `west.yml`, `mise.*`, `scripts/`, the workflow) runs everything. Add an app to `MATRIX` in `.github/workflows/build.yml` for CI to build it.

## Done means a test passed

When a change has behaviour a native_sim, QEMU or HIL test can observe (as `prusa_cam`'s integration suite does), write that test first and make it the pass/fail check. A bench checklist in the PR body is only for what no test can reach. Say how the change was verified: build only, native_sim/QEMU, or hardware.

## Workspace updates

```bash
mise run setup         # first time: west update + SDK + blobs + patches
mise run west-update   # after pulling a new manifest revision; then:
mise run check-skills  # flags CONFIG_* symbols in the skills that Zephyr renamed or removed
```

`check-skills` matters because assigning a renamed or removed symbol in a handwritten fragment (`prj.conf`, `boards/*.conf`, `--extra-conf`) aborts the Kconfig stage (`error: Aborting due to Kconfig warnings`): a stale skill sends you into a build failure whose cause is a doc. It does not catch C API drift; read `doc/releases/migration-guide-*.rst` for that. Fix the shared `zephyr` skill in dotfiles (it is workspace-neutral); facts about this repo go in the `zephyr-workspace` skill.

`west.yml` clones only the modules in `name-allowlist`. Don't drop modules from it to fix missing-symbol errors without checking what depends on them.

## Things the tree doesn't tell you

- `applications/common/<module>/` is shared app code, opted into with `include(.../common/<module>/<module>.cmake)` plus `rsource "../common/<module>/Kconfig"`. Its fragment adds sources to the `app` target, not a `zephyr_library()`: Zephyr reads `ZEPHYR_LIBS` before the app's CMakeLists runs, so such a library compiles but never links.
- `deps/modules/lib/rosterloh-drivers/` is the `rosterloh/zephyr-drivers` repo. Branch, commit and PR there, then `mise run west-update` after it merges. Never vendor its files here.
- Fixes to Zephyr and zenoh-pico not yet upstream are patch files under `zephyr/patches/`, applied by `west patch` (`zephyr/patches.yml`, `zephyr/patches-zephyr.yml`; one manifest per module). Editing a patch means updating its `sha256sum`. The `zephyr-workspace` skill has the add/retire procedure.
- Run west from the workspace root, not from inside `deps/zephyr`.

## Formatting

`mise run format` fixes in place, `mise run lint` checks (as CI does); per language `format:py|c|dts`, `lint:py|c|dts|cmake`. CMake style is check-only.

## Claude Code

`.claude/settings.json` denies reading secrets (`local.conf`, keys, `.env`), flashing and HIL runs (operator-only), force-push and `git reset --hard`/`git clean`. Its hooks lint each edited file and, before a turn ends with firmware changes, run `mise run lint` and the affected apps' twister suites (`.claude/hooks/`).
