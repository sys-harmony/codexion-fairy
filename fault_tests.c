#include "codexion_fairy.h"

/*
 * Each malloc, pthread_create and fork of a short run made to fail in turn
 * (fault.c, linked into a copy of the project): the program must stop,
 * without crashing, hanging, or leaving a process behind. A first run counts
 * the calls; past 12 of a kind, 12 of them, spread from the first to the last.
 * That count also tells whether the program has the threads, or the processes,
 * its subject asks for.
 *
 * And each thread made slow in turn: two of them, over and over, start to eat
 * a few milliseconds before they would die. A race that hardly ever shows does
 * then, in most runs.
 */

#define SEATS	4	/* coders, or philosophers, in g_args */

static const char	*g_args;
static const char	*g_kind;
static long			g_counts[3];	/* malloc, pthread_create, fork */
static char			g_uncounted[96];	/* how the run that counts them ended, if they are unknown */

/* "\n  malloc at fn (src/f.c:12)": the call that failed, from the addresses
 * fault.c left in path, or nothing. A program linked at a fixed address
 * (ELF's ET_EXEC) has its own in its symbols; the others, from their start. */
static const char	*where(const char *name, const char *path) {
	static char		res[600];
	const char		*prog = getenv("FAIRY_PROG");
	char			cmd[4400], fn[200] = "", loc[4200] = "", cwd[4096], *more;
	unsigned long	at = 0, start = 0;
	unsigned short	type = 0;
	FILE			*f;

	if ((f = fopen(path, "r"))) {
		if (fscanf(f, "%lx %lx", &at, &start) != 2)
			at = 0;
		fclose(f);
	}
	if (!at || !(f = fopen(prog, "r")))
		return "";
	if (fseek(f, 16, SEEK_SET) || fread(&type, sizeof(type), 1, f) != 1)
		type = 0;
	fclose(f);
	snprintf(cmd, sizeof(cmd), "addr2line -f -e '%s' %#lx 2> /dev/null", prog, type == 2 ? at : at - start);
	if (!(f = popen(cmd, "r")))
		return "";
	if (fscanf(f, "%199s %4199[^\n]", fn, loc) != 2 || *loc != '/' || !getcwd(cwd, sizeof(cwd)))
		*loc = '\0';
	pclose(f);
	if ((more = strstr(loc, " (discriminator")))
		*more = '\0';
	if (*loc)
		snprintf(res, sizeof(res), "\n  %s at %s (%.300s)", name, fn,
			loc + (!strncmp(loc, cwd, strlen(cwd)) ? strlen(cwd) + 1 : 0));
	return res;
}

static void	fail_one(void) {
	long				nth = g_current->ms;
	static const char	*what[] = {"malloc", "pthread_create", "fork"};
	char				spec[64];
	const char			*name = what[!strcmp(g_kind, "thread") ? 1 : !strcmp(g_kind, "fork") ? 2 : 0];
	char				path[] = "/tmp/codexion-fairy.whereXXXXXX";
	int					fd = mkstemp(path);
	const char			*at;
	t_run				run;

	if (fd < 0)
		die("fairy: mkstemp");
	close(fd);
	setenv("FAIRY_WHERE", path, 1);
	snprintf(spec, sizeof(spec), "%s:%ld", g_kind, nth);
	setenv("FAIRY_FAIL", spec, 1);
	run_program(NULL, g_args, 3000, &run);
	at = where(name, path);
	unlink(path);
	if (WIFSIGNALED(run.status) && !run.timed_out)
		fail("crashes when %s call %ld fails: %s%s", name, nth, strsignal(WTERMSIG(run.status)), at);
	if (run.timed_out)
		fail("still running %ld ms after %s call %ld failed: what was started must be stopped%s", run.ms, name, nth, at);
	if (run.left)
		fail("processes still running after %s call %ld failed and the program exited%s", name, nth, at);
	if (strstr(run.err, "ERROR: AddressSanitizer")) {
		fputs(run.err, stderr);
		_exit(1);
	}
	free_run(&run);
}

/* Counts the calls of a run; 0 if they are unknown: they are written at exit,
 * which a crash, a hang or _exit skips */
static int	count(long counts[3]) {
	char	path[] = "/tmp/codexion-fairy.countXXXXXX";
	int		fd = mkstemp(path);
	FILE	*f;
	t_run	run;
	int		known = 0;

	if (fd < 0)
		die("fairy: mkstemp");
	close(fd);
	setenv("FAIRY_COUNT", path, 1);
	run_program(NULL, g_args, 10000, &run);
	unsetenv("FAIRY_COUNT");
	if (run.timed_out)
		snprintf(g_uncounted, sizeof(g_uncounted), "is still running after %ld ms", run.ms);
	else if (WIFSIGNALED(run.status))
		snprintf(g_uncounted, sizeof(g_uncounted), "crashes (%s)", strsignal(WTERMSIG(run.status)));
	else
		snprintf(g_uncounted, sizeof(g_uncounted), "ends without a return from main or a call to exit");
	free_run(&run);
	memset(counts, 0, 3 * sizeof(*counts));
	if ((f = fopen(path, "r"))) {
		known = fscanf(f, "%ld %ld %ld", &counts[0], &counts[1], &counts[2]) == 3;
		if (!known)
			memset(counts, 0, 3 * sizeof(*counts));
		fclose(f);
	}
	unlink(path);
	return known;
}

/* Without a count, there is no telling what to make fail: say so */
static void	uncounted(void) {
	warning("a normal run %s: its %s and failures were NOT checked", g_uncounted, g_philo == 2 ? "processes" : "threads");
}

static const t_test	g_uncounted_test[] = {
	{"the calls of a normal run", uncounted},
};

/* A log can be right without a single thread: Codexion wants one per coder and
 * a separate one to monitor them, Philosophers one per philosopher, its bonus
 * a process per philosopher, the main one aside. */
static void	seats(void) {
	long	made = g_counts[g_philo == 2 ? 2 : 1];

	if (g_philo == 2 && made < SEATS)
		fail("%ld fork%s for %d philosophers: each must be a process, and the main one is not a philosopher",
			made, made == 1 ? "" : "s", SEATS);
	if (g_philo && made < SEATS)
		fail("%ld thread%s created for %d philosophers: each must be one", made, made == 1 ? "" : "s", SEATS);
	if (made < SEATS)
		fail("%ld thread%s created for %d coders: each must be one, and a separate one monitors them", made,
			made == 1 ? "" : "s", SEATS);
	if (!g_philo && made < SEATS + 1)
		fail("%ld threads created for %d coders: no separate thread monitors them", made, SEATS);
}

static const t_test	g_seats[] = {
	{"4 coders: a thread each, and one to monitor", seats},
};

static const t_test	g_philo_seats[] = {
	{"4 philosophers: a thread each", seats},
};

static const t_test	g_bonus_seats[] = {
	{"4 philosophers: a process each", seats},
};

/* A run with one thread slow: its log must still make sense */
static void	slow_run(void) {
	const char	*args = g_philo ? "2 125 60 60 10" : "2 125 60 30 30 10 0 edf";
	t_run		run;

	run_shown(args, LIVES, 4000, &run);
	check_order(args, &run);
	free_run(&run);
}

/* Several of them, as the race does not show each time: all at once, but for
 * the bonus, whose runs would share their named semaphores. The first that
 * fails is shown. */
static void	slow_one(void) {
	char	nth[16], text[4096];
	FILE	*err[6];
	pid_t	pid[6];
	int		status, failed = 0;
	size_t	n;

	snprintf(nth, sizeof(nth), "%ld", g_current->ms);
	setenv("FAIRY_SLOW", nth, 1);
	*g_loose = 2;	/* its words are the format test's: read them loosely */
	for (int i = 0; g_philo == 2 && i < 3; i++)
		slow_run();
	for (int i = 0; g_philo != 2 && i < 6; i++) {
		if (!(err[i] = tmpfile()) || (pid[i] = fork()) < 0)
			die("fairy: slow_one");
		if (pid[i])
			continue ;
		dup2(fileno(err[i]), STDERR_FILENO);
		slow_run();
		_exit(0);
	}
	for (int i = 0; g_philo != 2 && i < 6; i++) {
		if (waitpid(pid[i], &status, 0) == pid[i] && status && !failed++) {
			rewind(err[i]);
			n = fread(text, 1, sizeof(text) - 1, err[i]);
			fprintf(stderr, "%.*s", (int)n, text);
		}
		fclose(err[i]);
	}
	if (failed)
		_exit(1);
}

static const t_test	g_slow[] = {
	{"the main thread, slow after each lock it gives back", slow_one, .ms = 0},
	{"the 1st thread created, slow", slow_one, .ms = 1},
	{"the 2nd thread created, slow", slow_one, .ms = 2},
	{"the 3rd thread created, slow", slow_one, .ms = 3},
	{"the 4th thread created, slow", slow_one, .ms = 4},
};

/* How many of them to try: a table of two has two threads fewer than g_args',
 * a philosopher of the bonus has one, its monitor */
static size_t	slow_ones(void) {
	size_t	made = g_counts[1] > SEATS - 2 ? g_counts[1] - (SEATS - 2) : 0;

	if (g_philo == 2)
		return 2;
	return made + 1 < ARRAY_SIZE(g_slow) ? made + 1 : ARRAY_SIZE(g_slow);
}

int	main(void) {
	static const char	*kinds[] = {"malloc", "thread", "fork"};
	static const char	*calls[] = {"malloc", "pthread_create", "fork"};
	static const char	*titles[] = {"malloc fails", "pthread_create fails", "fork fails"};
	char				names[3][12][64];
	int					known;

	fairy_setup();
	g_args = g_philo ? "4 800 100 60 1" : "4 800 100 50 50 1 0 edf";
	known = count(g_counts);
	run_group(g_philo == 2 ? "processes" : "threads", !known ? g_uncounted_test
		: g_philo == 2 ? g_bonus_seats : g_philo ? g_philo_seats : g_seats, 1);
	if (known)
		run_group("one slow thread", g_slow, slow_ones());
	for (int k = 0; k < 3; k++) {
		long	n = g_counts[k];
		int		tests = n < 12 ? (int)n : 12;
		t_test	group[12];

		if (n == 0)
			continue ;
		for (int i = 0; i < tests; i++) {
			long	nth = tests == n ? i + 1 : 1 + i * (n - 1) / (tests - 1);

			snprintf(names[k][i], sizeof(names[k][i]), "%s call %ld of %ld", calls[k], nth, n);
			group[i] = (t_test){.name = names[k][i], .fn = fail_one, .ms = nth};
		}
		g_kind = kinds[k];
		run_group(titles[k], group, tests);
	}
	return fairy_summary();
}
