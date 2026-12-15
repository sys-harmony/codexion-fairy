#include "codexion_fairy.h"

/*
 * Each malloc, pthread_create and fork of a short run made to fail in turn
 * (fault.c, linked into a copy of the project): the program must stop,
 * without crashing, hanging, or leaving a process behind. A first run counts
 * the calls; past 12 of a kind, 12 of them, spread from the first to the last.
 */

static const char	*g_args;
static const char	*g_kind;

static void	fail_one(void) {
	long				nth = g_current->ms;
	static const char	*what[] = {"malloc", "pthread_create", "fork"};
	char				spec[64];
	const char			*name = what[!strcmp(g_kind, "thread") ? 1 : !strcmp(g_kind, "fork") ? 2 : 0];
	t_run				run;

	snprintf(spec, sizeof(spec), "%s:%ld", g_kind, nth);
	setenv("FAIRY_FAIL", spec, 1);
	run_program(NULL, g_args, 3000, &run);
	if (WIFSIGNALED(run.status) && !run.timed_out)
		fail("crashes when %s call %ld fails: %s", name, nth, strsignal(WTERMSIG(run.status)));
	if (run.timed_out)
		fail("still running %ld ms after %s call %ld failed: what was started must be stopped", run.ms, name, nth);
	if (run.left)
		fail("processes still running after %s call %ld failed and the program exited", name, nth);
	if (strstr(run.err, "ERROR: AddressSanitizer")) {
		fputs(run.err, stderr);
		_exit(1);
	}
	free_run(&run);
}

static void	count(long counts[3]) {
	char	path[] = "/tmp/codexion-fairy.countXXXXXX";
	int		fd = mkstemp(path);
	FILE	*f;
	t_run	run;

	if (fd < 0)
		die("fairy: mkstemp");
	close(fd);
	setenv("FAIRY_COUNT", path, 1);
	run_program(NULL, g_args, 10000, &run);
	unsetenv("FAIRY_COUNT");
	free_run(&run);
	memset(counts, 0, 3 * sizeof(*counts));
	if ((f = fopen(path, "r"))) {
		if (fscanf(f, "%ld %ld %ld", &counts[0], &counts[1], &counts[2]) != 3)
			counts[0] = counts[1] = counts[2] = 0;
		fclose(f);
	}
	unlink(path);
}

int	main(void) {
	static const char	*kinds[] = {"malloc", "thread", "fork"};
	static const char	*calls[] = {"malloc", "pthread_create", "fork"};
	static const char	*titles[] = {"malloc fails", "pthread_create fails", "fork fails"};
	long				counts[3];
	char				names[3][12][64];

	fairy_setup();
	g_args = g_philo ? "4 800 100 50 1" : "4 800 100 50 50 1 0 edf";
	count(counts);
	for (int k = 0; k < 3; k++) {
		long	n = counts[k];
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
