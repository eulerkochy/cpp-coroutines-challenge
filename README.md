# Build your own task and generator (C++ coroutines)

Eight test-driven stages that take you from an empty promise type to the core
of a coroutine library: a lazy `generator<T>` you can iterate with range-for, a
lazy `task<T>` you can `co_await`, symmetric transfer, `sync_wait` across
threads and `when_all`. No coroutine library, no `<generator>`: just
`<coroutine>`, your promise types and a doctest suite that tells you what to fix
next.

Guide and stage pages: <https://cppatlas.com/build/coroutines>. Grading is
remote by default (`./cppatlas submit`); running the tests locally is optional.

You edit four headers, one part at a time:

| File | Stages |
|------|--------|
| `include/my/generator.hpp` | 1-3 |
| `include/my/task.hpp` | 4-6 |
| `include/my/sync_wait.hpp` | 7 |
| `include/my/when_all.hpp` | 8 |

Everything else is the harness. If you get stuck, the
reference solution is public at
<https://github.com/eulerkochy/cpp-atlas/tree/main/challenges/coroutines/solution>.
Try each stage on your own first: the stage page's hints and the failure
messages are meant to get you there.

## Stages

| # | Stage | Spec |
|---|-------|------|
| 1 | The frame and the promise | <https://cppatlas.com/build/coroutines/coroutine-frame> |
| 2 | co_yield and iteration | <https://cppatlas.com/build/coroutines/yield-and-iterate> |
| 3 | Abandonment and exceptions | <https://cppatlas.com/build/coroutines/generator-lifetime> |
| 4 | A lazy task and its awaiter | <https://cppatlas.com/build/coroutines/lazy-task> |
| 5 | Continuations and exceptions | <https://cppatlas.com/build/coroutines/continuations> |
| 6 | Symmetric transfer | <https://cppatlas.com/build/coroutines/symmetric-transfer> |
| 7 | sync_wait and resuming on another thread | <https://cppatlas.com/build/coroutines/sync-wait> |
| 8 | when_all | <https://cppatlas.com/build/coroutines/when-all> |

`./cppatlas stages` prints the same list with links.

## Quick start

1. **Use this template.** Click **Use this template** on
   <https://github.com/eulerkochy/cpp-coroutines-challenge>
   (or go to
   <https://github.com/new?template_name=cpp-coroutines-challenge&template_owner=eulerkochy>)
   to create your own copy.
2. **Clone it** (or open it in a Codespace).
3. **Run `./cppatlas submit`.** For stage 1, first uncomment the two lines
   marked `STAGE 1` in `include/my/generator.hpp` (see
   <https://cppatlas.com/build/coroutines/coroutine-frame>). The command sends
   your four headers to the grader at <https://run.cppatlas.com>, prints a live
   `[tester::#N]` log, and when the stage passes advances `.cppatlas.json` to
   the next stage. Commit that file.
4. **Install the GitHub App.** Go to
   <https://github.com/apps/c-atlas-grader/installations/new>. Choosing "All
   repositories" is safe: repositories without a `.cppatlas.json` are ignored.
   Or pick just this repository.
5. **Push.** From then on, `git push` also grades your commit and posts a check
   named `cppatlas / coroutines` on it.

`./cppatlas submit` needs only `curl` and `python3` or `jq`. No local compiler
is required. The grader uses GCC 16.2 (default) or Clang 21 in C++23 mode.

```
./cppatlas submit                      # stages 1..current; advances on pass
./cppatlas submit --stage 3            # stages 1..3, never advances
./cppatlas submit --compiler clang     # gcc (default) or clang
./cppatlas submit --sanitize           # AddressSanitizer + UndefinedBehaviorSanitizer
./cppatlas help                        # all commands
```

Prefer a manual run on GitHub instead? The repository also has a workflow:
Actions tab, then "tests", then "Run workflow". It does not run on push.

## The edit-submit loop

1. Read the stage page (start with stage 1).
2. Edit the header for that stage.
3. Run `./cppatlas submit`.

`./cppatlas submit` grades stages 1 through your **current stage** and **stops
at the first failing stage**, so earlier stages act as regression tests while
you work on later ones. The starter headers compile but are deliberately
incomplete; stage 1 fails until you uncomment its two lines.

### Your progress: `.cppatlas.json`

The file `.cppatlas.json` at the repository root records which stage you are on:

```json
{"challenge":"coroutines","stage":1}
```

When stages 1..*stage* all pass, `./cppatlas submit` advances the file and tells you
which stage is next and where its page is.

**Commit the file after it advances** (`git add .cppatlas.json`). The GitHub App
reads the stage from that file at the pushed commit and grades stages
1..*stage*, so a push is green when your current stage passes. Explicit forms
(`--stage 3`, `./cppatlas test 3`, `--only 3`) never change the file. The file
must exist and `stage` must be 1 to 8, otherwise `./cppatlas` reports a clear
error. Once stage 8 passes you are done.

### Reading a failure

There are two kinds, and the log tells you which.

**A compile failure with a bullet list.** Each stage's tests check, before
compiling the test bodies, that your types have the members the stage needs. A
missing member is reported as one bullet instead of a wall of template errors:

```
stage 3 ✗ generator-lifetime (does not compile)

  Your coroutine types are missing something this stage needs:
    - stage 3 (generator-lifetime): my::generator<T> needs a move assignment operator `generator& operator=(generator&& other) noexcept`: destroy the frame you own (if any), then take other's.
```

Add exactly that member. If real compiler errors from your own code appear,
they are listed first ("fix these first"); they can be the reason a member
looks missing.

**A runtime diagnostic.** Your code compiled but a check failed. The message
names the test case, the line, what was expected, and a hint:

```
stage_01.cpp:91: ERROR: 1 Tracked/MoveOnly/NoDefault object(s) still alive after the generator was destroyed.
-> a coroutine frame was never destroyed (its parameters and locals live in the frame), ...
```

Every test also checks automatically, at its end, that every coroutine frame
it created was freed (a leaked frame is reported with its size), that no
instrumented object was destroyed twice or used after its death, and that no
instrumented object is still alive. A test that hangs (a coroutine nobody
resumes, a lost wakeup) is stopped after 8 seconds by a watchdog that names the
test case. A crash prints the stage and test case and suggests the sanitizer
run. The last line links to the spec page for the failing stage.

### Sanitizers

```
./cppatlas submit --sanitize
```

`--sanitize` grades with AddressSanitizer and UndefinedBehaviorSanitizer. Use
it whenever a stage crashes: resuming a destroyed frame, destroying a frame
twice, or reading a `co_yield`ed value after the generator moved on becomes an
immediate, precisely located report instead of a mystery crash three tests
later. It is slower, so use the plain run for the quick loop.

## Optional: run the tests locally

Remote grading is the default. Running the suite on your own machine is a
faster loop and lets you use a debugger, but it needs a toolchain
(see [Requirements](#requirements)).

```
./cppatlas doctor            # checks cmake, ninja, compilers, C++23 and sanitizer probes
./cppatlas test              # stages 1..current stage; advances when they pass
./cppatlas test --no-advance # same, but leave .cppatlas.json alone
./cppatlas test 3            # stages 1..3 (never advances)
./cppatlas test --only 3     # just stage 3 (never advances)
./cppatlas test -v           # full compiler / test output
./cppatlas test --preset asan-ubsan
./cppatlas stages            # list stages and spec links
./cppatlas clean             # delete build/
```

A stage that runs longer than 30 s locally is killed and the test case it was
in is named (change the limit with `CPPATLAS_TIMEOUT=60`); a single test case
that runs longer than 8 s is stopped by the watchdog
(`CPPATLAS_WATCHDOG_SECONDS=0` turns it off, for example while you sit in a
debugger).

### Option A: dev container / GitHub Codespaces (recommended)

Open the repository in a Codespace, or in VS Code run "Dev Containers: Reopen
in Container". You get GCC 16.2, Clang 21, CMake, Ninja, ccache, gdb and lldb,
with the sanitizers working.

```
./cppatlas test
```

Default compiler in the container is GCC 16.2 (`CXX=g++`). To use Clang for a
run: `CXX=clang++-21 ./cppatlas test`. Each compiler keeps its own build
directory, so switching is cheap.

### Option B: your own machine

You need bash, CMake, Ninja and a C++23 compiler (see [Requirements](#requirements)).

```
./cppatlas doctor
./cppatlas test
```

## Plain CMake and CTest (local)

```
cmake --preset debug                  # or: asan-ubsan
cmake --build --preset debug --target stage_03   # build one stage
ctest --preset debug -L stage-03                 # run it
cmake --build --preset debug          # all stages: only once every stage compiles
ctest --preset debug                  # all stages
```

Build one stage at a time until you reach the end: later stages' tests use
`static_assert` to require members you have not written yet, so a full
`cmake --build` stops on them.

Plain CMake builds into `build/<preset>`; `./cppatlas test` uses one directory per compiler, such as `build/debug-g++-16`. Targets are `stage_01` ... `stage_08`;
the `harness-selftest` test checks the harness itself and does not depend on
your code.

## Are the tests fair?

The generator stages (1-3) compile and pass against C++23's `std::generator`:

```
CPPATLAS_CMAKE_ARGS="-DUSE_STD=ON" ./cppatlas test 3
```

(This needs a standard library that ships `<generator>`: GCC 14 or newer;
libc++ 21 does not.) So those tests only check behavior the standard
guarantees. The standard library has no `task`, `sync_wait` or `when_all` yet
(`std::execution` is C++26), so stages 4-8 check the behavior their stage pages
specify, which follows the classic designs (cppcoro, libunifex, and the
`std::execution::task` proposal) rather than one library's quirks.

## Notes on the compilers

Stage 6 needs symmetric transfer to become a real tail call. Clang always does
that; GCC only with sibling-call optimization, which `-O0` turns off. The build
therefore adds `-foptimize-sibling-calls` for GCC (and, with sanitizers,
`-fno-sanitize-address-use-after-scope`, which would otherwise block it). You do
not need to do anything; it is explained in `CMakeLists.txt`.

## Requirements

Only for local testing (`./cppatlas test`). `./cppatlas submit` needs just `curl` and `python3` or `jq`.

- bash (the `./cppatlas` script is bash 3.2 compatible)
- CMake 3.25 or newer (`CMakePresets.json` uses preset schema version 6)
- Ninja
- A C++23 compiler and standard library. The verified ones are **GCC 16.2** and **Clang 21**; older compilers are unsupported.
- Optional: ccache (used automatically if found)

## Supported environments

| Tier | Environment | Status |
|------|-------------|--------|
| 1 | Dev container / Codespaces (Debian 13, GCC 16.2 default + Clang 21, ASan, UBSan, LSan) | Fully supported. Matches the grader's toolchain. |
| 2 | macOS with Homebrew GCC 16.2 or LLVM 21 | Supported. No LeakSanitizer on macOS (the harness's own frame-leak check still works). |
| 3 | Windows with MSVC | Not supported (the frame-leak check replaces `operator new`, which MSVC builds skip). Use the dev container or WSL. |

macOS notes: use Homebrew LLVM (`CXX=/opt/homebrew/opt/llvm/bin/clang++ ./cppatlas test`)
or Homebrew GCC (`CXX=g++-16`). Some Homebrew LLVM releases ship an
AddressSanitizer runtime that hangs during start-up; the build detects this
and links Apple's sanitizer runtime instead (see `cmake/Sanitizers.cmake`).

## Troubleshooting

- **A test "did not finish within 8 s" (watchdog)**: a coroutine is waiting for something that never resumes it. Typical causes: the continuation was never stored or never resumed (stage 5), a `condition_variable` was notified before `sync_wait` started waiting and the wait has no predicate (stage 7), a `when_all` counter that never reaches zero (stage 8).
- **A stage crashed with a segfault in stage 6**: the stack overflowed. The tests measure stack growth first and fail with an explanation; if you still see a crash, run with `--sanitize`.
- **Errors that mention concepts or `<coroutine>` in code you did not write**: your compiler may be too old. Check `$CXX --version` against [Requirements](#requirements).
- **Switched compiler or options and see odd results**: run `./cppatlas clean`.
- **Homebrew GCC on macOS cannot find `<stdio.h>`**: run `xcode-select --install` or set `SDKROOT=$(xcrun --show-sdk-path)`.

## License and third-party code

Your solution is yours. The test harness uses [doctest](https://github.com/doctest/doctest)
2.5.3 (MIT, Copyright (c) 2016-2023 Viktor Kirilov), vendored unmodified as
`tests/support/doctest.h`; its license is `tests/support/doctest.LICENSE.txt`
and the provenance is in `tests/support/THIRD_PARTY.md`.

