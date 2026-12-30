# AGENTS.md: Coding Agent Guidelines for RecoilEngine

This is a legacy codebase with over ten years of history. Protecting existing behavior matters more than tidying code. Read this file, then `CopilotHelper/HANDOFF.md`, before making any change.

## 1. Ground rules

1. **Change only what the task requires.** Do not modernize, reformat, or rename code you are not otherwise changing.
2. **Match the style of the file you're editing.** Do not run a formatter over whole files. If you must format, format only the lines you changed, and say so in the commit message.
3. **Do not change public surfaces without checking first.** Public surfaces include Lua bindings (`rts/Lua/`), the unitsync API, AI interfaces (`AI/`), mod and map-facing data formats, and anything covered by `coding-agents/BACKWARDS_COMPATIBILITY.md`. Read that document before any API change.
4. **Treat synced code as high risk.** See section 4.
5. **Do not add local-only workarounds.** Nothing that matters may live only in an untracked file or in `build-*/`. If a temporary override is unavoidable, record it in the handoff with a removal plan.
6. **Do not claim something is verified without evidence.** See section 6.
7. **Say what you did not test.** Untested areas go in your summary, not implied to be fine.

## 2. Build and launch

### Directories
- `build-arm64/`: native macOS build for local development. Use one build directory per task and state which one in your summary.
- `build-amd64-linux/`, `build-amd64-windows/`: Docker build outputs.

### Submodules
The repo uses submodules, including `rts/lib/MGL` (OpenGL-on-Metal layer) and `tools/pr-downloader`. After cloning or switching branches:
```bash
git submodule update --init --recursive
```

### Docker
```bash
docker-build-v2/build.sh linux
docker-build-v2/build.sh --compile linux -t engine-headless
```

### Native macOS build (rendering and MGL work)
Use `engine-legacy`. `engine-headless` has no graphics, so it cannot exercise the MGL or rendering paths.

```bash
cmake -B build-arm64 -DCMAKE_BUILD_TYPE=RelWithDebInfo   # default generator on this machine is Unix Makefiles
cmake --build build-arm64 --target engine-legacy
```

Build types: `DEBUG`, `RELEASE`, `RelWithDebInfo` (default), `PROFILE`.
Targets: `engine-legacy`, `engine-headless`, `engine-dedicated`, `unitsync`, `pr-downloader`, `tests`, `check`, `install`.

Use `engine-headless` only for tests that need no window or GL context.

### Canonical launch
Use this command. Do not invent other flags.
```bash
SPRING_DATADIR="$(pwd)/build-arm64:$(pwd)/cont" \
./build-arm64/spring \
  --window \
  --isolation \
  --isolation-dir="$(pwd)/build-arm64" \
  --config=build-arm64/springsettings.cfg \
  test_match.txt
```

The config file lives in the untracked build directory. Record any change to it in the handoff.

### Known platform limits (macOS)
- The active context on this machine reports `GL version: 4.1 Metal - 90.5`, `GL renderer: Apple M5`, `GLSL version: 4.10`, `max. storage buffer-bindings: 0`. This is Apple's driver string. Record these values in the handoff at the start of any rendering session.
- SSBO-dependent GL4 widgets fail with `'buffer' : syntax error` and disable themselves. This is expected on this platform. Do not try to fix those failures unless the task is explicitly about SSBO support.
- Open question: the log does not yet show whether MGL handles the GL calls or whether they go straight to Apple's driver. Do not assume either. Resolve it before relying on MGL-specific behavior.
- Any failure not covered by these limits is a real bug until shown otherwise.

### Build hygiene
- A build that fails is not a finished change. Do not commit a state that doesn't build.
- Python tooling in the build: `pip install` needs `--break-system-packages`.

## 3. Tests

Test sources are in `test/engine/`, use Catch2 (`#include <catch_amalgamated.hpp>`), and compile to `test_<Name>` executables. Test-writing details are in `test/AGENTS.md`.

```bash
cmake --build build-arm64 --target tests
ctest --test-dir build-arm64 --output-on-failure
build-arm64/test/test_Float3 "Float3"       # run one test case
build-arm64/test/test_Float3 -s             # show passing assertions too
```

- Use `check` when iterating on anything that affects the engine binary. Use bare `ctest` only when nothing relevant has changed.
- A test that passed before your change and fails after it is a regression. Investigate or report it. Do not delete or skip it.
- Do not disable a failing test to get a green run. If a skip is unavoidable, say why in the commit message and the handoff.

### macOS and MGL-specific tests
Run these after any change under `rts/Rendering/`, `rts/System/Platform/Mac/`, or `rts/lib/MGL/`:
`testGlobalRendering`, `testRenderBuffers`, `testMacTopology`, `testMouseInput`, `testUIScaling`, `testLuaOpenGL`.

Passing unit tests do not prove that rendering works. See section 6.

## 4. Synced code

The engine uses deterministic simulation for multiplayer. A desync is one of the most expensive bugs to find, so treat these as sync-sensitive by default:
- `rts/Sim/`, and anything under `rts/Game/` that changes unit, feature, or projectile state
- Code between `ENTER_SYNCED_CODE()` and `LEAVE_SYNCED_CODE()`
- Random number generation, floating-point math that feeds game state, and `streflop` use
- Synced Lua callins and synced Lua APIs

Rules:
- Do not change the order of synced operations, the types of synced values, or the values included in checksums without a sync-check plan.
- If unsure whether code is synced, look for `SYNCCHECK` and check whether it is reached from `ENTER_SYNCED_CODE`. If still unsure, treat it as synced and say so.
- Rendering, input, and UI code is normally unsynced, but a rendering helper that reads game state and writes back can affect sync.

## 5. Code conventions

- **Tabs** for indentation, per `.editorconfig`.
- **Line endings:** LF on Linux and macOS, CRLF on Windows. Preserve the existing line endings of any file you edit.
- **Headers:** new source files start with `/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */`. Do not add it to files you are not creating.
- **Include guards:** match the file's existing style. New headers use `#pragma once`. Do not migrate existing guards unless the task requires it.
- **Naming:** match the surrounding code. Do not rename identifiers for consistency.
- **Braces:** match the file you are in.
- **Includes:** relative to `rts/`, e.g. `#include "System/float3.h"`. Order: corresponding header, system, library, project.
- **Logging:** use `LOG_L(L_LEVEL, ...)`. Routine diagnostics belong at `L_DEBUG`. Do not leave `Spring.Echo`-style or `printf` debug output in committed code.
- **Errors:** `assert` for programmer errors; `LOG_L(L_ERROR, ...)` for recoverable runtime problems.
- **Platform code:** guard with `#ifdef WIN32`, `#ifdef __APPLE__`, `#ifdef HEADLESS`, or `#if defined(__GNUC__)` as appropriate. Keep platform branches small and clearly marked.

## 6. Verification

A change is verified only when there is evidence you can point to. Status labels must match the evidence.

| Label | Meaning | Required evidence |
|---|---|---|
| **Verified** | Checked by a human | Artifact path or observation note, what was checked, the human's name, and the date |
| **Inspected (agent)** | An agent viewed the artifact. Not signed off by a human | Artifact path and what the agent saw |
| **Checked** | Checked by an automated test or command | The exact command, its output, and the test name |
| **Claimed** | Believed to work, not independently checked | State this plainly |
| **Broken** | Known to fail | Symptom, reproduction steps, and the artifact that shows it |
| **Unknown** | Not yet tested | Say so |

Rules:
- Agents may write Checked, Claimed, Broken, Unknown, or Inspected (agent). Only a human may write Verified, and the human's name and date must appear with it.
- **Look at the image.** Do not decide a rendering is correct from pixel brightness, color thresholds, or a "non-empty" check. Those checks have already produced false results in this project.
- A screenshot that shows a feature absent is evidence of a bug, not a pass.
- Compare against a known-good reference image when one exists, and name it.
- A log line that says "success" is not evidence that output is correct. A shader can compile and still draw nothing.

For GL and shader changes, record `GL_VERSION`, `GL_RENDERER`, and `GLSL version` from the same run.

## 7. Commits and checkpoints

- One logical change per commit. Separate refactoring from behavior changes.
- Every commit must build and pass the relevant tests on its own. If a split leaves a commit that does not build, the split is wrong.
- Commit verified work before starting risky changes. Do not stack multiple unverified changes.
- Use explicit file lists or `git add -p`. Never `git add -A` on a dirty tree.
- Commit the submodule first, then update the parent's submodule pointer in the commit that depends on it.
- Never commit build outputs, binaries (`*.dylib`, `*.so`, `*.dll`), screenshots, or demo files. Add them to `.gitignore` if they keep appearing.
- Commit messages: an imperative subject line, then a body that says what was checked, what is only inspected, and what is not tested.
- Do not push unless the task says to.

Example:
```
Strip layout binding from UBO declarations in shader compile

Adds Shader::StripLayoutBinding() and post-link glUniformBlockBinding
for the three engine UBOs.

Checked: test_Shader passes; macOS suite 6/6.
Inspected (agent): terrain and units screenshots, human sign-off pending.
Known open: hover tooltip not rendering (see HANDOFF.md).
Not tested: Linux and Windows builds.
```

## 8. Working tree hygiene

- Before deleting or overwriting any pre-existing file (tracked or untracked) that you did not create in this session, copy it to `~/recoil-backups/<date>/` first, and save `git diff` for each repo to a patch file there.
- Files you created in this session as throwaway scripts or scratch output can be deleted without a backup. Say so in the handoff.
- Do not leave diagnostic widgets, debug flags, or temporary test scripts in the tree at the end of a session. If one is needed next session, list it in the handoff.
- Run `git diff --check` before committing.

## 9. Handoff protocol

Work on this codebase spans sessions and agents. The handoff keeps state from being lost or silently assumed.

### Files
- `CopilotHelper/HANDOFF.md`: current state. Overwritten at the end of each session. Earlier states are in git history.
- `CopilotHelper/TEST_COVERAGE_TRACKER.md`: which tests exist and their status.
- `CopilotHelper/MGL_Integration_Notes.md`: design notes for the MGL work.

### At the start of a session
1. Read `AGENTS.md`, then `CopilotHelper/HANDOFF.md`.
2. Run:
   ```bash
   git status --short
   git log --oneline -5
   git -C rts/lib/MGL status --short
   git -C rts/lib/MGL log --oneline -3
   ```
3. If the handoff disagrees with the repository, **trust the repository and the handoff's evidence paths, not its prose.** Record the discrepancy in your notes.
4. Write down the starting state before starting new work.

### At the end of a session
Overwrite `CopilotHelper/HANDOFF.md` using the template in that file. Every field is required. Write "none" when a field is empty.

### Rules for the handoff
- Never mark something Verified without a linked artifact and a note on who checked it.
- Do not carry a status forward without re-checking it. Confirm the artifact still exists and still shows what the handoff claims.
- Record failures as failures. A known bug belongs under "Known failures," not in a footnote.
- If a test that passed now fails, or the build breaks, stop and hand off with the failure and its evidence. Do not stack more work on it.
- Keep it short. Put history in commits and notes files.

## 10. AI usage policy

This fork is personal and experimental and is not submitted upstream. Items 2 and 3 below do not apply. Items 1, 4, and 5 still apply.

1. Disclose AI usage: the tool used and the extent of assistance.
2. ~~Changes intended for upstream must reference an accepted issue.~~ Not applicable.
3. ~~All AI-generated code must be tested by a human before it's relied on.~~ Applies to anything used beyond this fork. Not applicable here, but any human-facing claim still needs the section 6 labels.
4. No AI-generated media. Text and code only.
5. A human reviews and edits AI-generated content before it is committed.

See `AI_POLICY.md` for the full upstream policy.

## 11. Reference

- Official site: https://recoilengine.org
- Documentation: https://recoilengine.org/docs/
- Build guide: https://recoilengine.org/development/building-without-docker/
- Design docs: `coding-agents/ENGINE_PERFORMANCE.md`, `coding-agents/BACKWARDS_COMPATIBILITY.md`
- MGL: https://github.com/openglonmetal/MGL