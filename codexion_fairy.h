#ifndef CODEXION_FAIRY_H
# define CODEXION_FAIRY_H

// =============================
// 📚 Libraries
// =============================
# include <ctype.h>
# include <dirent.h>
# include <errno.h>
# include <fcntl.h>
# include <limits.h>
# include <math.h>
# include <poll.h>
# include <signal.h>
# include <stdarg.h>
# include <stdio.h>
# include <stdlib.h>
# include <string.h>
# include <time.h>
# include <unistd.h>
# include <sys/mman.h>
# include <sys/prctl.h>
# include <sys/resource.h>
# include <sys/stat.h>
# include <sys/time.h>
# include <sys/wait.h>

// =============================
// 🎨 Global define(s)
// =============================
# define GREEN			"\033[32m"
# define RED			"\033[31m"
# define YELLOW			"\033[33m"
# define BOLD			"\033[1m"
# define DIM			"\033[2m"
# define RESET			"\033[0m"
# define WIDTH			46		// as in run.sh
# define TEST_TIMEOUT	120		// seconds before a test counts as hanging (a run has its own deadline)
# define OUTPUT_LIMIT	(64 << 20)	// bytes a test may write to files
# define MAX_ARGS		12

// =============================
// 🧩 Type(s)
// =============================
/* What a run of the simulation must show. */
typedef enum e_expect {
	LIVES,		// nobody burns out; with a count of compiles, every coder reaches it and the program stops
	BURNS,		// someone burns out, on time, and the program stops
	KEEPS,		// no count: nobody burns out until the tester stops it
	REJECTS,	// invalid arguments: no simulation, an error
	ACCEPTS,	// valid arguments: the simulation runs
	ENDS		// a count of zero: refused, or over at once
}	t_expect;

/* A test runs fn, or the program with args and checks its log against expect. */
typedef struct s_test {
	const char	*name;
	void		(*fn)(void);
	const char	*args;
	t_expect	expect;
	int			tight;		// margin of 10 ms or less: on a noisy machine, a burnout only warns
	long		ms;			// KEEPS: how long it must run (1.5 s by default); a fault test: which call fails, which thread is slow
}	t_test;

/* The words of a subject: Codexion's coders and dongles, or Philosophers'. */
typedef struct s_words {
	const char	*take;		// "has taken a dongle"
	const char	*work;		// "is compiling"
	const char	*rest;		// "is debugging"
	const char	*idle;		// "is refactoring"
	const char	*end;		// "burned out"
	const char	*who;		// "coder"
	const char	*thing;		// "dongle"
	const char	*working;	// "compiling"
}	t_words;

/* What a run gave: stdout, stderr, how it ended, and how long it took. */
typedef struct s_run {
	char	*out;
	char	*err;
	size_t	out_len;
	int		status;		// as waitpid gives it
	int		timed_out;	// still running at the deadline: killed
	int		left;		// processes of its group still running after it exited
	long	ms;			// wall time
	long	cpu_ms;		// CPU time, user and system, its waited children included
}	t_run;

// =============================
// 🌍 Global variable(s)
// =============================
extern int				g_lenient;
extern const t_words	*g_words;
extern int				g_philo;	// 1 philo, 2 philo_bonus, 0 codexion
extern double			g_slack;	// ms of timing tolerance on top of the subject's, from the calibration
extern double			g_slack_heavy;	// the same, measured with 200 threads: for 50 of them or more
extern const t_test		*g_current;	// the test running, for its fn
extern int				*g_hung;	// shared by the tests: a run hung, the next ones are given less time
extern int				*g_loose;	// shared too: the log is not quite the subject's, see check_format
extern int				*g_beaten;	// shared too: a crowded level was lost, with a warning, see check_log

// =============================
// 🪄 Macro(s)
// =============================
# define ARRAY_SIZE(arr) (sizeof(arr) / sizeof(*(arr)))
# define RUN_GROUP(title, tests) run_group(title, tests, ARRAY_SIZE(tests))

// =============================
// 📋 Function prototype(s)
// =============================
// utils.c: running the program
void		fairy_setup(void);
int			wanted(const char *group);
int			split_args(const char *args, char **argv);
void		append(char **buf, size_t *len, size_t *cap, const char *data, size_t n);
void		run_program(const char *const *prefix, const char *args, long deadline_ms, t_run *run);
void		run_shown(const char *args, t_expect expect, long deadline_ms, t_run *run);
void		free_run(t_run *run);

// log.c: what a run shows
long		expected_ms(const char *args, t_expect expect);
int			too_few_cores(const char *args);
void		note_overrun(const char *args, const t_run *run);
void		check_format(const char *const *args);
void		reword(t_run *run);
void		check_log(const char *args, t_expect expect, int tight, const t_run *run);
void		check_ending(const char *args, t_expect expect, const t_run *run);
void		check_order(const char *args, const t_run *run);

void		die(const char *what) __attribute__((noreturn));
void		fail(const char *fmt, ...)
			__attribute__((noreturn, format(printf, 1, 2)));
void		warning(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void		section(const char *title);
void		run_group(const char *title, const t_test *tests, size_t n);
int			fairy_summary(void);
int			fairy_failures(void);

#endif //CODEXION_FAIRY_H
