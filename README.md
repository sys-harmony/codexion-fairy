<p align="center">
  <img src="assets/banner.svg" alt="codexion-fairy: a concurrency tester for 42's Codexion and Philosophers" width="100%">
</p>

<p align="center">
  <img alt="42 subject v1.5" src="https://img.shields.io/badge/42_subject-v1.5-a21caf?style=flat-square&labelColor=0d1117">
  <img alt="Philosophers v13.0" src="https://img.shields.io/badge/philosophers-v13.0-a21caf?style=flat-square&labelColor=0d1117">
  <img alt="Linux" src="https://img.shields.io/badge/platform-Linux-a21caf?style=flat-square&labelColor=0d1117&logo=linux&logoColor=white">
  <img alt="Bash 4.4+" src="https://img.shields.io/badge/Bash-4.4%2B-a21caf?style=flat-square&labelColor=0d1117&logo=gnubash&logoColor=white">
  <img alt="C" src="https://img.shields.io/badge/engine-C-a21caf?style=flat-square&labelColor=0d1117&logo=c&logoColor=white">
  <img alt="TSan, Helgrind and DRD" src="https://img.shields.io/badge/threads-TSan_%2B_Helgrind_%2B_DRD-a21caf?style=flat-square&labelColor=0d1117">
  <img alt="runtime ~1.5 min" src="https://img.shields.io/badge/runtime-~1.5_min-a21caf?style=flat-square&labelColor=0d1117">
  <img alt="license MIT" src="https://img.shields.io/badge/license-MIT-a21caf?style=flat-square&labelColor=0d1117">
</p>

<p align="center"><sub>Log invariants checked line by line · ThreadSanitizer, Helgrind and DRD summed up on your source line · timing calibrated on the machine · the engine of libft-fairy, printf-fairy and gnl-fairy</sub></p>

A tester for 42's **Codexion** (subject v1.5), and for **Philosophers** (v13.0), mandatory and bonus, the project Codexion replaces. It runs your program as the evaluator does, reads its log back against what must hold whatever the machine, then runs it again under ThreadSanitizer, Helgrind, DRD, AddressSanitizer and Valgrind, plus every check the subject asks for, in about a minute and a half (a little more for Philosophers and its bonus).

Part of a set with [libft-fairy](https://github.com/sys-harmony/libft-fairy), [printf-fairy](https://github.com/sys-harmony/printf-fairy) and [gnl-fairy](https://github.com/sys-harmony/gnl-fairy): same display, same verdicts, same engine.

## 🚀 Usage

Clone it inside your project, then run it:

```bash
git clone https://github.com/sys-harmony/codexion-fairy.git
./codexion-fairy/run.sh              # failing tests only
./codexion-fairy/run.sh -v           # every test
./codexion-fairy/run.sh --log        # and the whole run in codexion-fairy/trace.log
```

It finds the subject on its own: a Makefile at the root is Codexion; `philo/` and `philo_bonus/` are Philosophers and its bonus. The exit status is `0` when everything passed (warnings included), `1` otherwise, so it fits in a script or a CI.

## 📊 Output

A Codexion whose dongles ignore their cooldown:

```
╔════════════════════════════════════════════╗
║             CODEXION-FAIRY 🧚              ║
╚════════════════════════════════════════════╝

🔖 Subject .......................... Codexion
📂 Files ................................ Done
📖 README ............................... Done
📑 README sections ...................... Done
📝 Norm ................................. Done
🔧 Makefile ............................. Done
📦 Build ................................ Done
🧼 Clean rules .......................... Done
🔍 External functions ................... Done
🌍 Global variables ..................... Done
🧮 Priority queue ....................... Done
⏱️ Timing ........................... ±2.0 ms
🔨 Test build ........................... Done
🧪 Tests .............................. Failed

── burnout ───────────────────────────────────
[KO] 4 450 200 100 100 5 100 edf · the cooldown makes it
     ↳ compiles with a dongle released at 200: its cooldown of 100 ms ends at 300
       200 4 has taken a dongle
       200 4 has taken a dongle
       200 4 is compiling  ◀

── liveness · edf · run 1/2 ──────────────────
[KO] 2 500 100 100 100 5 100 edf
     ↳ compiles with a dongle released at 100: its cooldown of 100 ms ends at 200
       100 2 has taken a dongle
       100 2 has taken a dongle
       100 2 is compiling  ◀
…

💥 Faults ............................... Done
🧵 Thread checks ........................ Done
🧹 Cleanup .............................. Done

╔════════════════════════════════════════════╗
║            OH NO... YOU FAILED!            ║
╚════════════════════════════════════════════╝

✘ Tests · 5/89 tests failed · 82.33s
```

And one that reads its stop flag without the mutex, and takes two mutexes in both orders:

```
🧵 Thread checks ...................... Failed

── ThreadSanitizer ───────────────────────────
[KO] 4 2000 50 50 50 2 10 edf · to its count
     ↳ ThreadSanitizer: data race
       read at is_stopped (coders/time.c:27) · write at all_done (coders/monitor.c:50)
     ↳ ThreadSanitizer: lock-order-inversion (potential deadlock)
       lock at burned_out (coders/monitor.c:20) · lock at compile (coders/coder.c:44)
       full reports: codexion-fairy/threads.log
…
── Helgrind ──────────────────────────────────
[KO] 4 2000 50 50 50 2 10 edf · to its count
     ↳ Helgrind: lock order violated: a potential deadlock
       lock at burned_out (coders/monitor.c:19) · lock at compile (coders/coder.c:43)
```

Only what did not pass is listed, each time with its reason. A log that breaks a rule shows the line that broke it, marked `◀`, under the two lines before it. A tool's report shows where it starts in your code: both sides of a data race, both locks of an inversion. AddressSanitizer and Valgrind are summed up as in the other fairies.

- The full Helgrind, DRD and ThreadSanitizer reports are kept in `codexion-fairy/threads.log`, Valgrind's in `valgrind.log`, AddressSanitizer's in `sanitizer.log`, never printed.
- `--log` writes the whole run, every test as `-v` shows them, with the date, the commits, the tools' versions and the timing of the machine, to `codexion-fairy/trace.log` (or the file given: `--log=run.txt`).

## ⚖️ Failures and warnings

A **failure** is a bug or a clear subject violation. A **warning** is something debatable: worth a look, maybe a question from your evaluator, never a failure. A working project passes. Under the green or red verdict, a yellow line says so when there are warnings above, a failed run included.

Warnings:

- a burnout announced over 10 ms late but within this machine's tolerance (see Timing below)
- a phase that lasted well over its time (a sleep that wakes up late), timestamps that go back
- a burnout in a scenario whose margin is 10 ms or less, on a machine too noisy to tell; a machine whose CPU something else keeps busy
- a program that burns over half a core on a quiet table (busy waiting); someone done more than twice over the count
- under fifo, or with 200 threads on few cores: a burnout (the subject guarantees liveness under edf only)
- invalid arguments refused with exit status 0, or without a word; in Philosophers, anything about invalid arguments (its subject says nothing of them)
- a condition variable signalled without its mutex held (legal, often a bug); a thread never joined
- semaphores the bonus leaves in `/dev/shm` (they are unlinked after each run, so that the next one starts clean)
- memory still held at exit (Valgrind's *still reachable*)
- no `heap`, `sift` or `priority` anywhere in the sources: the priority queue Codexion asks for is for your evaluator to see
- a README without the *Blocking cases handled* or *Thread synchronization mechanisms* sections Codexion asks for, or not shaped as the subject describes
- a `static` variable outside any function; `norminette` or `valgrind` missing; a sanitizer that does not work on this kernel

## 🧪 What is checked

| Step | What |
|---|---|
| 🔖 Subject | Codexion with a Makefile at the root; Philosophers with `philo/`, and its bonus with `philo_bonus/` |
| 📂 Files | a Makefile and sources for each program; project files not committed, or deleted but still committed (warning) |
| 📖 README | at the root (failure), with the italic first line, *Description*, *Instructions*, *Resources* and how AI was used (warnings), in any language |
| 📑 README sections | Codexion's *Blocking cases handled* and *Thread synchronization mechanisms* (warnings) |
| 📝 Norm | `norminette` on the graded files |
| 🔧 Makefile | `$(NAME)`, `all`, `clean`, `fclean`, `re`; `cc` with `-Wall -Wextra -Werror`, and `-pthread` for Codexion, read in what `make -n` really runs |
| 📦 Build | built from scratch, then no relink |
| 🧼 Clean rules | `clean` removes the objects, `re` rebuilds, `fclean` leaves nothing, in a copy of the project |
| 🔍 External functions | each source compiled again without builtins (so that `printf` stays `printf`), against the subject's list: Codexion's, Philosophers', or its bonus's |
| 🌍 Global variables | none (failure); a `static` outside any function warns |
| 🧮 Priority queue | Codexion: a heap of your own, by its name (warning) |
| ⏱️ Timing | how late this machine wakes a thread that sleeps 1 ms, among 16 threads and among 200: the tolerance the timing checks add; whether something else keeps the CPU busy |
| 🧪 Tests | invalid arguments, then the scenarios below, their log read back |
| 💥 Faults | each `malloc`, `pthread_create` and `fork` of a short run failing in turn: no crash, no hang, no process left behind |
| 🧵 Thread checks | ThreadSanitizer, Helgrind, DRD, AddressSanitizer and Valgrind's leak check, on short runs |

**Invalid arguments:** too few, too many, negative, letters, digits then letters, a decimal, past `INT_MAX`, `UINT_MAX`, 2⁶⁴ + 10 (10 once wrapped), empty, zero coders, a scheduler other than `fifo` or `edf` (`EDF` included). The program must refuse them without running the simulation, crashing or hanging.

**The log**, line by line, whatever the scenario:

- every line is `<timestamp_in_ms> <id> <state>`, the id between 1 and n, the state one of the subject's five; nothing after a burnout or a death
- a coder takes a dongle neither while compiling nor while debugging, holds two at most, never compiles holding fewer, and two neighbours never compile at once; together, two neighbours hold three dongles at most, and the whole table n (in Philosophers' bonus, with the forks in the middle: n at most)
- alone at the table, a coder takes the only dongle, never a second, and never compiles
- a dongle is not used again before its cooldown is over
- compile, debug and refactor last at least their time (a ms of rounding)
- a burnout is announced after the deadline (last compile start + `time_to_burnout`), within 10 ms of it plus the machine's tolerance, and nobody runs past their deadline without one
- with a count, the program stops once everyone reached it, and everyone did

**Scenarios:** nine that must end in a burnout (one coder alone, a compile longer than the deadline, a cooldown that makes the times impossible, 100 coders...), eight where nobody may burn out under `edf` (odd and even tables, cooldowns, margins of 10 ms), two under `fifo` where a burnout only warns. For Philosophers, the evaluation's classics, `1 800 200 200`, `4 310 200 100`, `5 800 200 200 7`, `4 410 200 200`, `5 800 200 200` with no count (it must still run when stopped), and those of the other testers: ten deaths, nine where nobody dies. Where nobody may burn out, each scenario runs twice: a race does not show every time.

**The ladder:** ten levels, each harder than the last, up to the limits of the evaluation sheet, 200 philosophers and nothing under 60 ms (Codexion has no published sheet: the same limits). From `5 800 200 200 7` through 50, then 200 threads, margins of 10 ms, odd tables at 60 ms, up to `200 130 60 60 5` (`200 190 60 60 60 5 0 edf`). It stops at the first level that fails: the levels after it are harder still. With 50 threads or more, a burnout at a level with a margin of 10 ms fails only where the machine could keep up: the tolerance is the one measured among 200 threads, the run's own phases must have kept to their times (none over 10 ms late), and it takes a core for 25 threads (200 on 8 cores, as on 42's machines). Otherwise it warns, saying why. On fewer cores than that, any burnout among 50 threads or more only warns, as does a death announced late, or not at all. Who holds what, and for at least how long, always fails.

**Drift and CPU:** 10 seconds with a margin of 10 ms, for an implementation that slips a little each round (socrates runs 40); and the CPU a quiet table of five burns: over half a core, it waits busy (a warning, as in thales_tester). With a count, someone done more than twice over it warns too: the simulation is slow to stop.

**Faults:** a first run counts the calls; then each `malloc` (12 at most, spread from the first to the last), each `pthread_create` and, in the bonus, each `fork` fails in turn, through `-Wl,--wrap` in a copy of the project. The program must stop by itself within 3 seconds: a crash, a hang (threads started before the failure, waiting forever) or a philosopher left running fails.

**Thread checks:** a run to its count, a burnout alone, a burnout among others, under each tool. A data race, a lock order that can deadlock, a mutex unlocked while not locked or locked twice, a locked mutex destroyed fail; the tools slow the program down, so its log is not checked there, only the tools' reports, a crash, and that it stops. Leaks: Valgrind on the same runs.

## 🔍 How it works

- **The log is checked, not the clock.** Who holds what, in which order, for at least how long does not depend on the machine: those checks fail. Only the upper bounds of time do, and those get the subject's 10 ms plus a tolerance measured on the machine before the tests, `⏱️ Timing`: three times the 99th percentile of how late a 1 ms sleep wakes up, 2 ms at least.
- **A release comes before its log line.** A program releases its dongles, then says "is debugging": in between, a neighbour may take them and say so first. A coder whose compile time (and the cooldown after it) is up counts as having released, even before its line.
- **Timed runs alone, tools together.** The scenarios run one at a time, nothing else beside them; then ThreadSanitizer, Helgrind, DRD, AddressSanitizer and Valgrind all run in parallel, on the project's sources built again with `-g` and full paths, so that their reports point to your files.
- **Every test runs in its own process** (the fairy core), and the program in a process group of its own: a crash, a hang or a philosopher left running fails that test only. Once a run hangs, the next ones get 3 seconds.
- **Known false positives are dropped**: Helgrind's "dubious" signal from inside glibc's `pthread_cond_timedwait`, and, for the bonus, the leaks of the philosophers (a philosopher that dies from its monitor thread always leaves its stack "possibly lost"); their memory errors are AddressSanitizer's.
- A scenario is one line in a table: `{"4 410 200 100 100 5 0 edf", .args = "...", .expect = LIVES, .tight = 1}`.
- The scenarios of LazyPhilosophersTester and 42PhilosophersHelper were run on the reference projects first: those with a margin of 5 ms or less (`4 405 200 200`, `200 122 60 60`) were left out, under the subject's own 10 ms.

## 📋 Requirements

Linux with `bash` 4.4+, `cc` (AddressSanitizer and ThreadSanitizer used when available), `make`, `nm`, `valgrind`, `norminette`, `perl` and coreutils. On a recent kernel, the sanitizers may need `sudo sysctl vm.mmap_rnd_bits=28`: the tester says so.

## 🔬 Self-test

`selftest/selftest.sh` runs the tester on two reference projects, Codexion in `selftest/project` and Philosophers in `selftest/philo`, which must pass without a warning, then on a copy of them broken by each patch of `selftest/bugs` (a data race, a lock order inversion, a cooldown ignored, a monitor too slow, a log that goes on after a burnout, a leak, a use after free, orphan processes...), which must fail with the lines the patch expects (a hang after a `pthread_create` that fails, a crash on a `malloc` that fails, busy waiting...). The CI runs it on Ubuntu 22.04 with mawk, as on 42's machines, and on the latest Ubuntu with gawk.

## 📁 Structure

```
codexion-fairy/
├── assets/banner.svg    # this page's banner
├── LICENSE              # MIT
├── run.sh               # the steps; its "fairy core" is shared with libft-fairy, printf-fairy and gnl-fairy
├── utils.c              # running the program, reading its log; the C fairy core
├── codexion_fairy.h
├── calib.c              # how late this machine wakes a sleeping thread
├── args_tests.c         # invalid arguments
├── sim_tests.c          # the scenarios
├── tool_tests.c         # ThreadSanitizer, Helgrind, DRD, AddressSanitizer
├── fault.c              # malloc, pthread_create, fork that fail on demand
├── fault_tests.c        # each of them failing in turn
└── selftest/            # reference projects, bugs, and the script that runs them
```

## 💖 Credits

Created with ✨ by **sys-harmony**. Scenarios and ideas taken from [LazyPhilosophersTester](https://github.com/MichelleJiam/LazyPhilosophersTester) (MichelleJiam), [42PhilosophersHelper](https://github.com/AbdallahZerfaoui/42PhilosophersHelper) (AbdallahZerfaoui), [socrates](https://github.com/nesvoboda/socrates) (nesvoboda) and [thales_tester](https://github.com/Rz-Rz/thales_tester) (Rz-Rz): thanks to them. Issues and new scenarios are welcome. Released under the [MIT License](LICENSE).
