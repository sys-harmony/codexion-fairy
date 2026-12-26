<p align="center">
  <img src="assets/banner.svg" alt="codexion-fairy: a concurrency tester for 42's Codexion and Philosophers" width="100%">
</p>

<p align="center">
  <a href="https://github.com/sys-harmony/codexion-fairy/actions/workflows/selftest.yml"><img alt="selftest" src="https://img.shields.io/github/actions/workflow/status/sys-harmony/codexion-fairy/selftest.yml?branch=main&style=flat-square&label=selftest&labelColor=0d1117"></a>
  <img alt="42 subject v1.5" src="https://img.shields.io/badge/42_subject-v1.5-a21caf?style=flat-square&labelColor=0d1117">
  <img alt="Philosophers v13.0" src="https://img.shields.io/badge/philosophers-v13.0-a21caf?style=flat-square&labelColor=0d1117">
  <img alt="Linux" src="https://img.shields.io/badge/platform-Linux-a21caf?style=flat-square&labelColor=0d1117&logo=linux&logoColor=white">
  <img alt="Bash 4.4+" src="https://img.shields.io/badge/Bash-4.4%2B-a21caf?style=flat-square&labelColor=0d1117&logo=gnubash&logoColor=white">
  <img alt="C" src="https://img.shields.io/badge/engine-C-a21caf?style=flat-square&labelColor=0d1117&logo=c&logoColor=white">
  <img alt="TSan, Helgrind and DRD" src="https://img.shields.io/badge/threads-TSan_%2B_Helgrind_%2B_DRD-a21caf?style=flat-square&labelColor=0d1117">
  <img alt="runtime ~1.5 min" src="https://img.shields.io/badge/runtime-~1.5_min-a21caf?style=flat-square&labelColor=0d1117">
  <img alt="license MIT" src="https://img.shields.io/badge/license-MIT-a21caf?style=flat-square&labelColor=0d1117">
</p>

<p align="center"><sub>Every line of the log checked · ThreadSanitizer, Helgrind and DRD brought down to your source line · one engine shared by four testers</sub></p>

A tester for 42's **Codexion** (subject v1.5) and for **Philosophers** (v13.0), mandatory and bonus, the project it replaces. It runs your program as the evaluator does and checks its log line by line, then runs it again under ThreadSanitizer, Helgrind, DRD, AddressSanitizer and Valgrind, plus every check the subject asks for, in about a minute and a half (three minutes for Philosophers and its bonus).

One of four testers, with [libft-fairy](https://github.com/sys-harmony/libft-fairy), [printf-fairy](https://github.com/sys-harmony/printf-fairy) and [gnl-fairy](https://github.com/sys-harmony/gnl-fairy): same display, same verdicts, same engine.

**Under the hood:** a Bash driver checks the subject's rules while the test binaries build in parallel. The timed scenarios then run one at a time, with no tool attached, on the binary your Makefile built. The tools come after, on copies built for them: they slow the program down, so only their reports count there, not the times. `-Wl,--wrap` makes `malloc`, `pthread_create` and `fork` fail on demand. One engine for the four testers, itself tested on every push against two reference projects and known bugs.

## 🚀 Usage

Clone it inside your project, then run it:

```bash
git clone https://github.com/sys-harmony/codexion-fairy.git
./codexion-fairy/run.sh          # failing tests only
./codexion-fairy/run.sh -v       # every test
./codexion-fairy/run.sh -x       # up to the first failure only
./codexion-fairy/run.sh --log    # failing tests here, every test in codexion-fairy/trace.log
```

It finds the subject on its own: a Makefile at the root is Codexion, `philo/` and `philo_bonus/` are Philosophers and its bonus.

The exit status is `0` when everything passed (warnings included), `1` otherwise, and `2` when the tester cannot run (a missing tool, an unknown option), so it fits in a script or a CI. Colors show on a terminal only, and never with `NO_COLOR` set: redirected to a file, the output is plain text.

`--log` writes a trace to `codexion-fairy/trace.log`, or elsewhere with `--log=FILE`: what `-v` shows, without colors, under the date, the commits of the tester and of your project, the system, its timing, and the versions of `cc`, `valgrind` and `norminette`. One file to keep from a CI run or to show in an evaluation.

`-x` (or `--fail-fast`) stops at the first failure: the test that failed is shown, then the verdict; the steps after it do not run. A run takes seconds instead of minutes while you fix one thing at a time, but only a run without it gives the whole picture.

While you fix one thing, `FAIRY_ONLY` runs only some of the tests, after the static checks: `FAIRY_ONLY="threads" ./codexion-fairy/run.sh` takes a few seconds. The names are `arguments`, `burnout`, `liveness`, `arbitration`, `ladder`, `drift`, `cpu`, `faults` and `threads`, or `static` for none of them.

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
⏳ Timing ............................ ±2.0 ms
🔨 Test build ........................... Done
🧪 Tests .............................. Failed

── burnout ───────────────────────────────────
[KO] 4 450 200 100 100 5 100 edf · the cooldown makes it
     ↳ takes a dongle released at 200: its cooldown of 100 ms ends at 300
       200 3 is debugging
       200 1 is debugging
       200 2 has taken a dongle  ◀

── liveness · edf · run 1/2 ──────────────────
[KO] 2 500 100 100 100 5 100 edf
     ↳ takes a dongle released at 100: its cooldown of 100 ms ends at 200
       0 1 is compiling
       100 1 is debugging
       100 2 has taken a dongle  ◀
     … the same in 1 more test:
       2 500 100 100 100 5 100 edf (in liveness · edf · run 2/2)
…

💥 Faults ............................... Done
🧵 Thread checks ........................ Done
🧹 Cleanup .............................. Done

╔════════════════════════════════════════════╗
║            OH NO... YOU FAILED!            ║
╚════════════════════════════════════════════╝

✘ Tests · 9/93 tests failed · 81.70s
```

And one that reads its stop flag without the mutex:

```
🧵 Thread checks ...................... Failed

── ThreadSanitizer ───────────────────────────
[KO] 4 2000 50 50 50 2 10 edf · to its count
     ↳ ThreadSanitizer: data race
       read at is_stopped (coders/time.c:27) · write at all_done (coders/monitor.c:54)
       full reports: codexion-fairy/threads.log
…
```

Only what did not pass is listed, each time with its reason. A log that breaks a rule shows the line that broke it, marked `◀`, under the two lines before it.

A failure whose reason repeats an earlier one is not shown again: the first one says in how many more tests it happened and names up to three of them. `-v` and the trace still show every test.

- A log that is not worded or spaced as the subject's (tabs included) fails once, with its lines next to the subject's. The other tests then read it by its keywords, and still find the bugs underneath.
- A thread report comes down to where it starts in your code: both sides of a data race, both locks of an inversion. AddressSanitizer's and Valgrind's are summed up the same way, once per issue.
- The full reports are kept in `codexion-fairy/threads.log`, `sanitizer.log` and `valgrind.log`, never printed: `-v` adds the tests that passed, not thousands of lines.

## ⚖️ Failures and warnings

A **failure** is a bug or a clear subject violation. A **warning** is something debatable: worth a look, maybe a question from your evaluator, never a failure; a test that only warns shows `[WARN]`, not `[KO]`. A working project passes. Under the green or red verdict, a yellow line says so when there are warnings above, a failed run included.

Warnings, for Codexion and Philosophers:

- colour codes in the log, when they are all that differs from the subject's: a terminal hides them, a file or a script does not
- what this machine may be to blame for: a burnout announced over 10 ms late but within the tolerance measured here, a sleep that wakes up late, a burnout with a margin of 10 ms or less when the machine is too noisy, too busy or short of cores to tell, or among 50 threads or more whose phases last what was asked
- timestamps that go back: the time is not taken under the print lock
- a program that burns over half a core on a quiet table (busy waiting), or someone done more than twice over the count
- at an even table, rounds longer than they need to be: they use up the margin a little each time
- a program that exits over a second after the end: a thread that sleeps in one go does not see it
- a burnout under `fifo`: the subject guarantees liveness under `edf` only
- invalid arguments refused with exit status 0, or without a word; in Philosophers, anything about them (its subject says nothing)
- a condition variable signalled without its mutex held (legal, often a bug)
- a bonus whose log gets lost through a pipe (`| cat`, `> file`): a philosopher killed loses what `printf` still held
- semaphores the bonus leaves in `/dev/shm` when it ends by itself (removed after each run, so that the next one starts clean; those another program uses are left alone)
- memory still held at exit (Valgrind's *still reachable*)
- no `heap`, `sift` or `priority` in the code or the names of its files, comments aside: your evaluator will look for the priority queue
- a README that is not in English, or does not look like the subject's description; a `static` variable outside any function
- `norminette` or `valgrind` missing, `valgrind` or a sanitizer not working: that check did not run, and the tester says how to install or fix it

## 🧪 What is checked

| Step | What |
|---|---|
| 🔖 Subject | Codexion with a Makefile at the root; Philosophers with `philo/`, and its bonus with `philo_bonus/` |
| 📂 Files | a Makefile and sources for each program; project files not committed, or deleted but still committed (warning) |
| 📖 README | at the root (failure), in English as both subjects ask, with their first line in italics, word for word, *Description*, *Instructions*, *Resources* and how AI was used (warnings) |
| 📑 README sections | Codexion's *Blocking cases handled* and *Thread synchronization mechanisms* (warnings) |
| 📝 Norm | `norminette` on the graded files |
| 🔧 Makefile | `$(NAME)`, `all`, `clean`, `fclean`, `re`; `cc` with `-Wall -Wextra -Werror`, and `-pthread` for Codexion, read in what `make -n` really runs |
| 📦 Build | built from scratch, then no relink |
| 🧼 Clean rules | `clean` removes the objects, `re` rebuilds, `fclean` leaves nothing, in a copy of the project; when a changed header rebuilds nothing, a line says so, without a warning: the subject does not ask for it |
| 🔍 External functions | each source compiled again without builtins (so that `printf` stays `printf`), against the subject's list: Codexion's, Philosophers', or its bonus's |
| 🌍 Global variables | none (failure); a `static` outside any function warns |
| 🧮 Priority queue | Codexion: a heap of your own, by its name (warning) |
| ⏳ Timing | how late this machine wakes a thread that sleeps 1 ms, among 16 threads and among 200: the tolerance the timing checks add; whether something else keeps the CPU busy |
| 🧪 Tests | invalid arguments, the log's format, then the scenarios below, their log read back |
| 💥 Faults | a thread per coder and one to monitor them, a thread per philosopher, a process each in the bonus; each thread slowed down in turn; then each `malloc`, `pthread_create` and `fork` of a short run failing in turn: no crash, no hang, no process left behind |
| 🧵 Thread checks | ThreadSanitizer, Helgrind, DRD, AddressSanitizer and Valgrind's leak check, on short runs (Philosophers' at 60 ms or more, as its evaluation sheet asks) |

**Invalid arguments:** too few, too many, negative, letters, a decimal, past `INT_MAX`, 2⁶⁴ + 10 (10 once wrapped), empty, zero coders, a scheduler other than `fifo` or `edf` (`EDF` included). The program must refuse them without running the simulation, crashing or hanging. A count of zero may be refused, or over at once.

**The log**, line by line, whatever the scenario:

- every line is `<timestamp_in_ms> <id> <state>`, with one of the subject's five states, word for word (checked first, on two runs), and nothing follows a burnout
- nobody takes a dongle while compiling or debugging, or one that a neighbour is compiling with; nobody compiles with fewer than two, or beside a neighbour who does; alone at the table, a coder takes the only dongle and never compiles
- a dongle is not taken again before its cooldown is over, even to wait and compile later
- compile, debug and refactor last at least their time
- a burnout is announced within 10 ms of the deadline (last compile start + `time_to_burnout`), plus the machine's tolerance, and nobody outlives theirs
- the program stops once everyone reached the count, and everyone did; without a count, it never goes silent

**Scenarios:** ten that must end in a burnout (one coder alone, a compile longer than the deadline, a cooldown that makes the times impossible, 100 coders...), nine where nobody may burn out under `edf`, two under `fifo`. For Philosophers, the evaluation's classics and those of the other testers: eleven deaths, eleven where nobody dies. Where nobody may burn out, each runs twice: a race does not show every time.

**Arbitration:** two coders and a long cooldown, so that both wait in the queue when the dongles come back. Whoever waited first must be served, under `fifo` as under `edf`: the first to ask also has the nearest deadline. A log cannot tell the two schedulers apart, nor who waits for which dongle at a larger table: that part is for your evaluator. They rarely differ anyway: every coder has the same times and asks right after refactoring, so whoever asks first always has the nearest deadline. A program that asks for both dongles at once serves the same order under both, and so do the scenarios here; they part only at the second dongle of a program that takes one, then waits for the other, and even there only in corner cases (no refactoring time and a long cooldown).

**The ladder:** ten levels, each harder than the last, up to the limits of Philosophers' evaluation sheet, 200 philosophers and nothing under 60 ms (Codexion has no published sheet). It goes from `5 800 200 200 200 5 0 edf` to `200 190 60 60 60 5 0 edf`, through 50, then 200 threads and margins of 10 ms, stops at the first level lost and says how many it climbed. The last three put 50 threads or more on a margin of 10 ms, where a single late wake-up is enough for a burnout: each is tried three times. If someone burns out every time, the median of the phases tells why: when half the compiles (or the debugs) last over 5 ms too long, plus the machine's tolerance, in each of the three runs, the program sleeps too long and the level fails; otherwise it only warns. There, the same program may pass on one run and not on the next: that is a measure, not a verdict. It also takes a core for 25 threads to judge (200 on 8 cores, as on 42's machines): with fewer, a burnout there only warns.

**Drift and CPU:** 10 seconds with a margin of 10 ms, for a program that slips a little each round. The time between two meals is measured there too: at an even table, neighbours take turns, so two meals, or a meal and a sleep, are all a round needs. A program that thinks for 3 ms more survives among 4 philosophers, but has lost a third of its margin among 200. And the CPU a quiet table of five burns: over half a core, it waits busy.

**Faults:** the calls of a short run are counted first: a program with fewer threads, or processes, than its subject asks for fails, however right its log. If that run crashes or hangs, nothing can be counted: a warning says that this step checked nothing. Then each `malloc` (12 at most, from the first to the last), each `pthread_create` and, in the bonus, each `fork` fails in turn. The program must stop by itself within 3 seconds: a crash, a hang (threads started before the failure, waiting forever) or a process left running fails, with the line of your code whose call failed.

**One slow thread:** at a table of two where everyone eats 5 ms before they would die, one thread at a time loses the CPU for 5 to 15 ms whenever it gives a lock back, as the scheduler may decide. A monitor that reads the last meal, unlocks, then declares the death is caught there: the log says that a philosopher eats, then dies a few milliseconds later. On its own, that race hardly ever shows, and no thread checker reports it: every access is under a lock.

**Thread checks:** a run to its count, a burnout alone, a burnout among others, under each tool. A data race, a lock order that can deadlock, a mutex misused, an invalid access, a leak fail.

## 🔍 How it works

- **The log is checked, not the clock.** Who holds what, in which order, for at least how long does not depend on the machine. Only the upper bounds of time do: they get the subject's 10 ms plus a tolerance measured before the tests (`⏳ Timing`), three times the 99th percentile of how late a 1 ms sleep wakes up, 2 ms at least.
- **Timing and tools never mix.** The scenarios run one at a time, nothing else beside them. ThreadSanitizer, Helgrind, DRD, AddressSanitizer and Valgrind come after, in parallel, each on its own run: there, only a report, a crash or a program that never stops fails.
- **A release comes before its log line.** A program releases its dongles, then says "is debugging": in between, a neighbour may take them and say so first. A coder whose compile time (and the cooldown after it) is up counts as having released.
- **The log is read whole.** Through a pipe, `printf` keeps its lines until the program exits, and a killed process loses them. The bonus, and the runs the tester stops itself, go through `stdbuf -oL`: each line is written at once, as on a terminal.
- **Every test runs in its own process**, the program in a process group of its own: a crash, a hang or a philosopher left running fails that test only. Once a run hangs, the next ones get less time.
- `valgrind` is tried on a small program first: where it does not start, or reports bugs that are not there, its checks are skipped and the tester says why.
- Known false positives are dropped: Helgrind's "dubious" signal from inside glibc's `pthread_cond_timedwait`, and the stack a philosopher of the bonus leaves when it dies from its monitor thread.

## ✅ Self-test

The tester is tested too. It must pass a reference Codexion and a reference Philosophers with its bonus without a warning, and catch known bugs, one patch each, with the runs that show it and the lines it must report. All are solutions to the subjects, so they stay in a private repository. `selftest/selftest.sh` runs the tester on all of them, as cloned in a project; GitHub Actions does it on every push and pull request, on Ubuntu 22.04 with `mawk` as on 42's machines and on the latest Ubuntu with `gawk`, and keeps the traces.

## 📋 Requirements

Linux with `bash` 4.4+, `cc` (AddressSanitizer and ThreadSanitizer used when available), `make`, `nm`, `valgrind`, `norminette` (`pipx install norminette`), `perl` and coreutils. A missing tool stops the run with the package that provides it; `valgrind` and `norminette` only skip their check. ThreadSanitizer runs under `setarch -R`, without which it seldom starts on a recent kernel; AddressSanitizer may need `sudo sysctl vm.mmap_rnd_bits=28` there: the tester says so.

## 📁 Structure

```
codexion-fairy/
├── .github/workflows/   # the self-test, on every push
├── assets/banner.svg    # this page's banner
├── LICENSE              # MIT
├── run.sh               # the steps; its "fairy core" is shared by the four testers
├── utils.c              # running the program; the C fairy core
├── log.c                # reading its log, line by line, against the subject's rules
├── codexion_fairy.h
├── calib.c              # how late this machine wakes a sleeping thread
├── args_tests.c         # invalid arguments
├── sim_tests.c          # the scenarios
├── tool_tests.c         # ThreadSanitizer, Helgrind, DRD, AddressSanitizer
├── fault.c              # malloc, pthread_create, fork that fail on demand
├── fault_tests.c        # each of them failing in turn
└── selftest/            # runs the tester on reference projects and known bugs (private)
```

Adding a scenario: one line in a table of `sim_tests.c`, `{"4 410 200 100 100 5 0 edf", .args = "4 410 200 100 100 5 0 edf", .expect = LIVES, .tight = 1}`.

## 💖 Credits

Created with ✨ by **sys-harmony**. Scenarios and ideas taken from [LazyPhilosophersTester](https://github.com/MichelleJiam/LazyPhilosophersTester) (MichelleJiam), [42PhilosophersHelper](https://github.com/AbdallahZerfaoui/42PhilosophersHelper) (AbdallahZerfaoui), [socrates](https://github.com/nesvoboda/socrates) (nesvoboda) and [thales_tester](https://github.com/Rz-Rz/thales_tester) (Rz-Rz): thanks to them. Issues and new scenarios are welcome. Released under the [MIT License](LICENSE).
