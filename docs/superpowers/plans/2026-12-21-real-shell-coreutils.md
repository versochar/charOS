# Real Shell and Coreutils Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make `wsh64` a practical interactive shell with tested parsing, pipelines, redirection, shell state, external ELF commands, and job control.

**Architecture:** Keep parsing host-testable and independent of syscalls, then execute its bounded command model in `wsh64`. Extend the existing spawn/FD and PTY interfaces only where required; package small static ELF64 utilities under `/boot/apps`. The shell owns child jobs; `wlterm64` remains the PTY frontend.

**Tech Stack:** Freestanding C, charOS `lib64` syscalls, host C tests, Makefile, QEMU/QMP integration tests.

**Spec:** `docs/superpowers/specs/2026-12-21-real-shell-and-coreutils-design.md`

## Global Constraints

- Keep documentation in Turkish and do not commit changes.
- Preserve `wlterm64`'s existing GUI-app job list; `wsh64` owns PTY child job control.
- Environment variables are expanded in `wsh64`; no environment block is passed to children.
- Stateful builtins (`export`, `fg`, `bg`, `wait`, `kill`) are rejected in pipelines/redirections.
- Keep static ELF64 support; do not add a dynamic linker or third-party dependencies.
- Physical USB boot remains user-verified.

## Review Focus

1. **Parser bounds and malformed syntax:** line/word/stage overflow, unmatched quotes, missing redirection operands; assert deterministic parse errors without writes past fixed buffers in `test_wshparse`.
2. **FD lifetime across pipelines:** parent and child copies must close unused ends so EOF and broken-pipe behavior can occur; exercise EOF and output in QMP pipeline tests.
3. **Spawn-pointer validation:** invalid user `fds[3]` pointers or descriptors must fail without corrupting task state; cover kernel syscall validation and regression VM.
4. **Foreground process-group transitions:** Ctrl-C/Ctrl-Z must affect the current foreground job, not the shell or unrelated jobs; exercise stop/continue/exit through PTY QMP.
5. **Disk ELF failure paths:** absent, malformed, or oversized `/boot/apps` images must report spawn failure and preserve shell usability; cover missing executable plus standard boot regression.

---

### Task 1: Bounded shell parser and host tests

**Files:**
- Create: `user/gui/wsh_parse.h`
- Create: `user/gui/wsh_parse.c`
- Create: `tests/host/test_wshparse.c`
- Modify: `Makefile`

**Interfaces:**
- Produces `wsh_parse(const char *line, struct wsh_program *out) -> int`, returning 0 on success and a negative parse error otherwise.
- `struct wsh_program` contains at most 8 pipelines; each pipeline contains at most 8 stages, each stage at most 16 argv words, plus optional input/output path, append flag, background flag, and `;`/`&&`/`||` continuation.
- Words are decoded for quoting/escaping during parse. `$NAME` and `$?` remain explicit expansion markers or source spans for the executor; globbing remains an execution-time operation.

- [ ] Add host tests for plain commands, single/double quotes, escaped spaces, empty quoted arguments, `|`, `<`, `>`, `>>`, `;`, `&&`, `||`, and trailing `&`.
- [ ] Add host tests for unmatched quote, operator without operand, repeated redirection, and each fixed-capacity overflow.
- [ ] Add `test-wshparse` Make target compiling only `wsh_parse.c` and `test_wshparse.c`; run it and confirm new behavior fails first.
- [ ] Add `test-wshparse` to the aggregate host-test/check target so it runs under `make check`.
- [ ] Implement the bounded lexer/parser and return errors for invalid or over-capacity syntax without partial output.
- [ ] Run `make test-wshparse` and verify all parser cases pass.

### Task 2: Spawn with selected stdio and PTY helper API

**Files:**
- Modify: `include/user64/charos64.h`
- Modify: `user/lib64/ulib64.c`
- Modify: `kernel/arch/x86_64/kernel64.c`
- Modify: `tests/host` or existing kernel syscall tests as appropriate

**Interfaces:**
- Add `u_spawn_child_fds(const char *prog, const char *args, const int fds[3])`; preserve `u_spawn_child()` as the NULL-fd compatibility wrapper.
- `SYS_SPAWN_CHILD` argument 3 is NULL for inherited stdio or a validated user pointer to three open FD numbers. The child receives references to those descriptions at FD 0/1/2.
- Add `u_posix_openpt(int flags)`, `u_grantpt(int fd)`, `u_unlockpt(int fd)`, and `u_ptsname(int fd, char *buf, unsigned long size)` on top of current `/dev/ptmx` and `TIOCSPTLCK` behavior; implement `TIOCGPTPEER` only if the existing FD/device model supports it without an ABI conflict.

- [ ] Add/extend syscall tests for NULL stdio inheritance, valid selected FDs, invalid pointer, invalid FD, and independent close/refcount behavior.
- [ ] Extend the syscall handler to validate/copy the three FD values before creating a task; leave task state unchanged on failure.
- [ ] Add user-library wrappers and keep `u_spawn_child()` source-compatible.
- [ ] Add PTY helper tests or a small freestanding `wptytest64` that opens, unlocks, and names a PTY.
- [ ] Run the focused kernel/lib64 tests and `make check64`.

### Task 3: Shell execution, variables, globbing, pipelines, and redirection

**Files:**
- Modify: `user/gui/wsh64.c`
- Modify: `Makefile`
- Modify: `user/gui/wsh_parse.h` only if implementation feedback requires a compatible parser-model correction
- Modify: `include/user64/charos64.h` only for missing existing FD/pipe/open flags wrappers
- Modify: `user/lib64/ulib64.c` only for those wrappers
- Modify: `scripts/i3_advanced_qmp_test.py`

**Interfaces:**
- Consumes `wsh_parse()` and `u_spawn_child_fds()`.
- Add shell state for bounded `NAME=value` assignments and last status; expand `$NAME`/`$?` before globbing.
- Execute pipeline stages with real pipe FDs, redirections, and parent-side closure of unused ends. Apply `;`, `&&`, and `||` short-circuit rules; run background pipelines without blocking the prompt.
- Implement `export`, assignment, and statusless builtins; reject stateful builtins when redirected or piped. Expand `*` and `?` one path segment at a time through `u_readdir`; leave unmatched patterns unchanged.

- [ ] Add QMP assertions for `echo a | cat`, output redirection, append, input redirection, `true &&`, `false ||`, `;`, variable expansion, `$?`, and one matching/unmatched glob.
- [ ] Implement single-command redirection and shell state first; run the focused QMP test and verify these assertions fail before implementation.
- [ ] Link `wsh_parse.c` into the `wsh64` ELF/blob target while retaining its host-test target.
- [ ] Implement pipelines with FD closure and selected child stdio; verify pipeline output and EOF.
- [ ] Implement conditionals, background marker, variable expansion, and segment globbing.
- [ ] Add explicit error assertions for malformed input and stateful builtin in a pipeline.
- [ ] Run `make test-wshparse` and the advanced QMP test.

### Task 4: Static ELF coreutils and `/boot/apps` packaging

**Files:**
- Create: `user/gui/wls64.c`, `user/gui/wsleep64.c`, `user/gui/wps64.c`, `user/gui/wkill64.c`, `user/gui/wgrep64.c`, `user/gui/wwc64.c`
- Modify: `Makefile`
- Modify: `kernel/arch/x86_64/kernel64.c`
- Modify: `scripts/i3_advanced_qmp_test.py`

**Interfaces:**
- Build each utility as a static `gui64.ld` ELF64 under `build/gui64/`; install it into GUI ISO/USB `/boot/apps/`.
- Resolve command names first against embedded shell commands, then `/boot/apps/<name>`; spawn disk ELF64 with the requested stdio descriptors. Keep `wecho64` and `wcat64` behavior compatible.
- Utilities use existing `charos64.h` calls and return nonzero status on invalid arguments or I/O errors.

- [ ] Add QMP checks that `/boot/apps/wls64`, `wcat64`, and `wecho64` execute and that missing commands report an error without terminating the shell.
- [ ] Build `wls64`, `wsleep64`, `wps64`, `wkill64`, `wgrep64`, and `wwc64` as independent ELF targets; test each focused utility behavior where host testing is possible.
- [ ] Extend `k64_spawn_attached`/child spawn lookup to load `/boot/apps/<name>` ELF64 while retaining embedded-blob lookup precedence and safe failure behavior.
- [ ] Add all utilities to the GUI ISO and USB image dependencies and copy commands.
- [ ] Package `wsh64`, `wecho64`, and `wcat64` as `/boot/apps/` ELFs as well as the new utilities.
- [ ] Run the advanced QMP test and GUI image build.

### Task 5: Shell-owned job control and PTY semantics

**Files:**
- Modify: `kernel/arch/x86_64/kernel64.c`
- Modify: `include/user64/charos64.h`
- Modify: `user/lib64/ulib64.c`
- Modify: `user/gui/wsh64.c`
- Modify: `user/gui/wlterm64.c` only where needed to keep it a PTY frontend
- Modify: `scripts/i3_advanced_qmp_test.py`

**Interfaces:**
- Add `WCONTINUED` status reporting while preserving existing raw exit status expectations.
- Keep `wsh64` as the sole controller for its direct children: maintain process-group job records and implement `jobs`, `wait`, `fg`, `bg`, and `kill`.
- Implement the specified subset of `ICANON`, `ECHO`, `ISIG`, `IXON`, and `TOSTOP`, including Ctrl-D EOF, Ctrl-S/Ctrl-Q flow control, and background `SIGTTIN`/`SIGTTOU` behavior.
- `wlterm64` forwards terminal input/output and reaps only the outer shell process; its existing GUI application job list remains independent.

- [ ] Add QMP assertions for background `sleep &`, `jobs`, `wait`, `fg`, `bg`, `kill`, Ctrl-C, Ctrl-Z, continue reporting, and terminal input/output signals.
- [ ] Add kernel tests for `WCONTINUED`, Ctrl-D, IXON, and background process-group I/O; confirm each new case fails before implementation.
- [ ] Implement the kernel PTY and wait status changes with existing ABI tests passing.
- [ ] Implement `wsh64` job records and builtins; ensure only direct children are waited on.
- [ ] Verify `wlterm64` does not independently signal/reap shell child jobs and existing GUI job behavior remains unchanged.
- [ ] Run focused PTY tests, advanced QMP, and existing terminal regression tests.

### Task 6: Full integration, documentation, and verification

**Files:**
- Modify: `scripts/i3_advanced_qmp_test.py`
- Modify: `docs/BUILD_AND_TEST.md`
- Modify: `docs/KNOWN_ISSUES.md`
- Modify: `docs/ROADMAP.md`
- Modify: `CHANGELOG.md`
- Modify: `third_party/i3/CHAROS_ADAPTATION.md`

- [ ] Run `make test-wshparse`, `make check`, and `make check64`; record actual results.
- [ ] Run `make test-i3core`, `make test-i3config`, and `make test-wlcomp64`; verify previous baselines remain green.
- [ ] Run full OVMF VM, `scripts/i3_advanced_qmp_test.py`, VirtualBox i3 test, multi-HID QMP, EHCI64 harness, and USB GUI boot; distinguish unavailable tools from failures.
- [ ] Update Turkish docs with implemented shell syntax, utilities, limits, and measured test counts; do not claim unsupported POSIX behavior.
- [ ] Inspect `git diff --check`, `git status --short`, and the complete diff; leave all changes uncommitted.

## Implementation Notes

- The existing worktree contains uncommitted work. Execute this plan in a separate worktree so those edits and generated images are not overwritten or mixed with this feature.
- Do not assume `TIOCGPTPEER`, append mode, selected-FD spawn, or arbitrary ELF path loading already exists; verify the syscall/VFS contracts before implementing each dependent task.
- If an interface cannot safely support the approved design without changing its semantics, stop at that boundary and ask before broadening the ABI.
