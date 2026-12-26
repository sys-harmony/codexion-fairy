#include "codexion_fairy.h"

/*
 * The simulation, run as the evaluator runs it, its log read back (see
 * check_log): who holds what, how long each phase lasts, when a burnout is
 * announced, that it stops. A margin of 10 ms or less is "tight": on a
 * machine too noisy to tell, a burnout there only warns. Those where nobody
 * may burn out run FAIRY_REPEAT times (2 by default): a race does not show
 * every time.
 *
 * Then a ladder, harder at each level, up to the limits of the evaluation
 * sheet (200 philosophers, nothing under 60 ms, applied to Codexion too):
 * it stops at the first level that is lost: a failure, but with 10 ms of margin
 * for 50 threads or more, where it only warns unless their phases are too long.
 * Then 10 s with a margin of 10 ms, for a drift, and the CPU a quiet table
 * burns, for busy waiting.
 *
 * Scenarios and ideas from LazyPhilosophersTester, 42PhilosophersHelper,
 * socrates and thales_tester.
 */

/* ************************************************************************** */
/*                                 Codexion                                   */
/* ************************************************************************** */

static const t_test	g_burnouts[] = {
	{"1 800 200 200 200 3 0 fifo · alone, one dongle", .args = "1 800 200 200 200 3 0 fifo", .expect = BURNS},
	{"4 310 200 100 100 5 0 fifo", .args = "4 310 200 100 100 5 0 fifo", .expect = BURNS},
	{"4 310 200 100 100 5 0 edf", .args = "4 310 200 100 100 5 0 edf", .expect = BURNS},
	{"2 250 300 100 100 3 0 edf · compiles past the deadline", .args = "2 250 300 100 100 3 0 edf", .expect = BURNS},
	{"4 450 200 100 100 5 100 edf · the cooldown makes it", .args = "4 450 200 100 100 5 100 edf", .expect = BURNS},
	{"4 600 400 100 100 3 0 edf · compiles too long for the others", .args = "4 600 400 100 100 3 0 edf", .expect = BURNS},
	{"2 600 500 100 100 3 0 fifo", .args = "2 600 500 100 100 3 0 fifo", .expect = BURNS},
	{"3 500 400 50 50 3 0 edf", .args = "3 500 400 50 50 3 0 edf", .expect = BURNS},
	{"2 300 100 2000 100 3 0 edf · the other one debugs for 2 s", .args = "2 300 100 2000 100 3 0 edf", .expect = BURNS},
	{"100 400 300 50 50 3 0 edf · 100 coders", .args = "100 400 300 50 50 3 0 edf", .expect = BURNS},
};

/* Liveness: the subject guarantees it under edf, when the times allow */
static const t_test	g_edf[] = {
	{"5 800 200 200 200 5 0 edf", .args = "5 800 200 200 200 5 0 edf", .expect = LIVES},
	{"4 410 200 100 100 5 0 edf", .args = "4 410 200 100 100 5 0 edf", .expect = LIVES, .tight = 1},
	{"5 650 200 100 100 5 0 edf", .args = "5 650 200 100 100 5 0 edf", .expect = LIVES},
	{"5 600 150 100 50 5 0 edf", .args = "5 600 150 100 50 5 0 edf", .expect = LIVES},
	{"3 650 200 30 30 5 0 edf · odd, a short rest", .args = "3 650 200 30 30 5 0 edf", .expect = LIVES},
	{"3 700 200 100 100 4 0 edf", .args = "3 700 200 100 100 4 0 edf", .expect = LIVES},
	{"2 500 100 100 100 5 100 edf", .args = "2 500 100 100 100 5 100 edf", .expect = LIVES},
	{"4 600 100 100 100 5 50 edf", .args = "4 600 100 100 100 5 50 edf", .expect = LIVES},
	{"6 800 200 100 100 1 0 edf · stops at one compile each", .args = "6 800 200 100 100 1 0 edf", .expect = LIVES},
};

/* Not guaranteed under fifo: there, a burnout only warns (see check_log) */
static const t_test	g_fifo[] = {
	{"5 800 200 200 200 5 0 fifo", .args = "5 800 200 200 200 5 0 fifo", .expect = LIVES},
	{"4 600 100 100 100 5 50 fifo", .args = "4 600 100 100 100 5 50 fifo", .expect = LIVES},
};

/* Who is served next: with a cooldown longer than the pause between two
 * compiles, both coders are in the queue when the dongles come back (see
 * check_turn) */
static const t_test	g_arbitration[] = {
	{"2 5000 60 10 10 8 40 fifo · each in turn", .args = "2 5000 60 10 10 8 40 fifo", .expect = LIVES},
	{"2 5000 60 10 10 8 40 edf · each in turn", .args = "2 5000 60 10 10 8 40 edf", .expect = LIVES},
};

static const t_test	g_ladder[] = {
	{"1 · 5 800 200 200 200 5 0 edf", .args = "5 800 200 200 200 5 0 edf", .expect = LIVES},
	{"2 · 4 410 200 100 100 5 0 edf · a margin of 10 ms", .args = "4 410 200 100 100 5 0 edf", .expect = LIVES, .tight = 1},
	{"3 · 50 800 200 100 100 3 0 edf · 50 coders", .args = "50 800 200 100 100 3 0 edf", .expect = LIVES},
	{"4 · 200 800 200 100 100 3 0 edf · 200 coders", .args = "200 800 200 100 100 3 0 edf", .expect = LIVES},
	{"5 · 5 610 200 100 100 5 0 edf · odd, 10 ms", .args = "5 610 200 100 100 5 0 edf", .expect = LIVES, .tight = 1},
	{"6 · 4 190 60 60 60 5 0 edf · 60 ms", .args = "4 190 60 60 60 5 0 edf", .expect = LIVES, .tight = 1},
	{"7 · 5 190 60 60 60 5 0 edf · odd, 60 ms", .args = "5 190 60 60 60 5 0 edf", .expect = LIVES, .tight = 1},
	{"8 · 200 410 200 100 100 3 0 edf · 200 coders, 10 ms", .args = "200 410 200 100 100 3 0 edf", .expect = LIVES, .tight = 1},
	{"9 · 199 190 60 60 60 5 0 edf · 199 coders, 60 ms", .args = "199 190 60 60 60 5 0 edf", .expect = LIVES, .tight = 1},
	{"10 · 200 190 60 60 60 5 0 edf · 200 coders, 60 ms", .args = "200 190 60 60 60 5 0 edf", .expect = LIVES, .tight = 1},
};

static const t_test	g_drift[] = {
	{"4 410 200 100 100 25 0 edf · 10 s, 10 ms", .args = "4 410 200 100 100 25 0 edf", .expect = LIVES, .tight = 1},
};

/* ************************************************************************** */
/*                     Philosophers, threads or processes                     */
/* ************************************************************************** */

static const t_test	g_deaths[] = {
	{"1 800 200 200 · alone, one fork", .args = "1 800 200 200", .expect = BURNS},
	{"4 310 200 100", .args = "4 310 200 100", .expect = BURNS},
	{"4 200 205 200 · eats past the deadline", .args = "4 200 205 200", .expect = BURNS},
	{"2 300 200 200 3", .args = "2 300 200 200 3", .expect = BURNS},
	{"4 600 400 400", .args = "4 600 400 400", .expect = BURNS},
	{"2 600 500 200", .args = "2 600 500 200", .expect = BURNS},
	{"3 500 400 60", .args = "3 500 400 60", .expect = BURNS},
	{"5 800 600 100", .args = "5 800 600 100", .expect = BURNS},
	{"5 800 400 300 2", .args = "5 800 400 300 2", .expect = BURNS},
	{"2 300 100 2000 · the other one sleeps for 2 s", .args = "2 300 100 2000", .expect = BURNS},
	{"100 400 300 60 · 100 philosophers", .args = "100 400 300 60", .expect = BURNS},
};

static const t_test	g_lives[] = {
	{"5 800 200 200 7", .args = "5 800 200 200 7", .expect = LIVES},
	{"4 410 200 200 5", .args = "4 410 200 200 5", .expect = LIVES, .tight = 1},
	{"5 600 150 150 7", .args = "5 600 150 150 7", .expect = LIVES},
	{"5 610 200 200 5", .args = "5 610 200 200 5", .expect = LIVES, .tight = 1},
	{"3 650 200 60 5 · odd, a short sleep", .args = "3 650 200 60 5", .expect = LIVES},
	{"3 610 200 100 5", .args = "3 610 200 100 5", .expect = LIVES, .tight = 1},
	{"2 410 200 200 5", .args = "2 410 200 200 5", .expect = LIVES, .tight = 1},
	{"5 800 200 200 1 · stops at one meal each", .args = "5 800 200 200 1", .expect = LIVES},
	{"5 10000 200 200 1 · stops long before a death", .args = "5 10000 200 200 1", .expect = LIVES},
	{"5 800 200 200 · no count: runs until stopped", .args = "5 800 200 200", .expect = KEEPS},
	{"4 410 200 200 · no count", .args = "4 410 200 200", .expect = KEEPS, .tight = 1},
};

static const t_test	g_philo_ladder[] = {
	{"1 · 5 800 200 200 7", .args = "5 800 200 200 7", .expect = LIVES},
	{"2 · 4 410 200 200 7 · a margin of 10 ms", .args = "4 410 200 200 7", .expect = LIVES, .tight = 1},
	{"3 · 50 800 200 200 3 · 50 philosophers", .args = "50 800 200 200 3", .expect = LIVES},
	{"4 · 200 800 200 200 3 · 200 philosophers", .args = "200 800 200 200 3", .expect = LIVES},
	{"5 · 5 610 200 200 5 · odd, 10 ms", .args = "5 610 200 200 5", .expect = LIVES, .tight = 1},
	{"6 · 4 130 60 60 7 · 60 ms", .args = "4 130 60 60 7", .expect = LIVES, .tight = 1},
	{"7 · 5 190 60 60 7 · odd, 60 ms", .args = "5 190 60 60 7", .expect = LIVES, .tight = 1},
	{"8 · 200 410 200 200 3 · 200 philosophers, 10 ms", .args = "200 410 200 200 3", .expect = LIVES, .tight = 1},
	{"9 · 199 190 60 60 5 · 199 philosophers, 60 ms", .args = "199 190 60 60 5", .expect = LIVES, .tight = 1},
	{"10 · 200 130 60 60 5 · 200 philosophers, 60 ms", .args = "200 130 60 60 5", .expect = LIVES, .tight = 1},
};

static const t_test	g_philo_drift[] = {
	{"4 410 200 200 · 10 s, 10 ms", .args = "4 410 200 200", .expect = KEEPS, .tight = 1, .ms = 10000},
};

/* ************************************************************************** */
/*                                  groups                                    */
/* ************************************************************************** */

/* Every state shows before a burnout; what is said at the end, after a count */
static void	log_format(void) {
	static const char *const	codexion[] = {"4 310 200 100 100 5 0 edf", "4 800 100 50 50 1 0 edf", NULL};
	static const char *const	philo[] = {"4 310 200 100", "4 800 100 60 1", NULL};

	check_format(g_philo ? philo : codexion);
}

static const t_test	g_format[] = {
	{"every line as the subject writes it", log_format, .args = NULL},
};

/* A group, FAIRY_REPEAT times over */
static void	group(const char *title, const t_test *tests, size_t n) {
	const char	*s = getenv("FAIRY_REPEAT");
	int			times = s ? atoi(s) : 2;
	char		name[128];

	for (int i = 1; i <= times; i++) {
		if (times > 1)
			snprintf(name, sizeof(name), "%s · run %d/%d", title, i, times);
		else
			snprintf(name, sizeof(name), "%s", title);
		run_group(name, tests, n);
	}
}

/* The ladder: a level at a time, up to the first that is lost */
static void	ladder(const t_test *levels, size_t n) {
	int	failed = fairy_failures();

	*g_beaten = 0;
	for (size_t i = 0; i < n; i++) {
		run_group("ladder · up to the evaluation's limits", &levels[i], 1);
		if (fairy_failures() > failed || *g_beaten) {
			printf("     " DIM "it climbs %zu level%s of %zu" RESET "\n", i, i == 1 ? "" : "s", n);
			return ;
		}
	}
}

static int	count_lines(const char *s) {
	int	n = 0;

	for (; (s = strchr(s, '\n')); s++)
		n++;
	return n;
}

/* The same death line by line, then through a plain pipe: there, a philosopher
 * killed loses what printf still held. Right on a terminal: a warning. */
static void	lost_log(void) {
	t_run	shown, piped;

	run_shown(g_current->args, BURNS, 5000, &shown);
	run_program(NULL, g_current->args, 5000, &piped);
	if (count_lines(piped.out) * 2 < count_lines(shown.out))
		warning("%d lines of its log out of %d get through a pipe (| cat, > file): killed, a philosopher loses what printf still held",
			count_lines(piped.out), count_lines(shown.out));
	free_run(&shown);
	free_run(&piped);
}

static const t_test	g_lost_log[] = {
	{"4 310 200 100 · its log through a pipe", lost_log, .args = "4 310 200 100"},
};

/* A quiet table: a busy-waiting program burns a core where a sleeping one
 * barely shows. Over half a core: a warning, as in thales_tester. */
static void	cpu_use(void) {
	t_run	run;

	run_shown(g_current->args, LIVES, 10000, &run);
	check_ending(g_current->args, LIVES, &run);
	if (run.ms > 0 && run.cpu_ms * 2 > run.ms)
		warning("%ld ms of CPU in %ld ms (%ld%% of a core): it waits busy, a usleep in the loops would do",
			run.cpu_ms, run.ms, run.cpu_ms * 100 / run.ms);
	free_run(&run);
}

static const t_test	g_cpu[] = {
	{"5 800 200 200 200 3 0 edf · the CPU it burns", cpu_use, .args = "5 800 200 200 200 3 0 edf"},
};

static const t_test	g_philo_cpu[] = {
	{"5 800 200 200 3 · the CPU it burns", cpu_use, .args = "5 800 200 200 3"},
};

int	main(void) {
	fairy_setup();
	RUN_GROUP("log format", g_format);
	if (wanted("burnout") && !g_philo)
		RUN_GROUP("burnout", g_burnouts);
	else if (wanted("burnout"))
		RUN_GROUP("deaths", g_deaths);
	if (wanted("burnout") && g_philo == 2)
		RUN_GROUP("output", g_lost_log);
	if (wanted("liveness") && !g_philo) {
		group("liveness · edf", g_edf, ARRAY_SIZE(g_edf));
		group("liveness · fifo", g_fifo, ARRAY_SIZE(g_fifo));
	} else if (wanted("liveness"))
		group("nobody dies", g_lives, ARRAY_SIZE(g_lives));
	if (wanted("arbitration") && !g_philo)
		RUN_GROUP("arbitration", g_arbitration);
	if (wanted("ladder"))
		ladder(g_philo ? g_philo_ladder : g_ladder, ARRAY_SIZE(g_ladder));
	if (wanted("drift"))
		run_group("drift", g_philo ? g_philo_drift : g_drift, 1);
	if (wanted("cpu"))
		run_group("CPU", g_philo ? g_philo_cpu : g_cpu, 1);
	return fairy_summary();
}
