#include "codexion_fairy.h"

/*
 * The program runs as the evaluator runs it: built by its Makefile, given
 * arguments, its log read back. Nothing in the log depends on the machine
 * but the times, so the log is checked for what must hold whatever the
 * machine (who holds what, in which order, for at least how long) and the
 * times against the subject's 10 ms plus g_slack, the tolerance run.sh
 * measured on this machine before the tests (calib.c).
 */

const t_words	*g_words;
int				g_philo;
double			g_slack = 2;
double			g_slack_heavy = 2;
const t_test	*g_current;
int				*g_hung;
int				*g_loose;

static const t_words	g_codexion_words = {
	"has taken a dongle", "is compiling", "is debugging", "is refactoring", "burned out",
	"coder", "dongle", "compiling"
};
static const t_words	g_philo_words = {
	"has taken a fork", "is eating", "is sleeping", "is thinking", "died",
	"philosopher", "fork", "eating"
};

/* The subject and the tolerance, from run.sh. */
void	fairy_setup(void) {
	const char	*s = getenv("FAIRY_SUBJECT");
	const char	*slack = getenv("FAIRY_SLACK");
	const char	*heavy = getenv("FAIRY_SLACK_HEAVY");

	g_philo = !s || !strcmp(s, "codexion") ? 0 : !strcmp(s, "philo") ? 1 : 2;
	g_words = g_philo ? &g_philo_words : &g_codexion_words;
	if (slack && atof(slack) > 0)
		g_slack = atof(slack);
	g_slack_heavy = heavy && atof(heavy) > 0 ? atof(heavy) : g_slack;
	g_hung = mmap(NULL, 2 * sizeof(int), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (g_hung == MAP_FAILED)
		die("fairy: mmap");
	g_loose = g_hung + 1;
}

/* Is this group to run? All are, unless FAIRY_ONLY names some (see run.sh). */
int	wanted(const char *group) {
	const char	*only = getenv("FAIRY_ONLY");
	size_t		n = strlen(group);

	if (!only || !*only)
		return 1;
	for (const char *s = only; (s = strstr(s, group)); s += n)
		if ((s == only || s[-1] == ' ') && (!s[n] || s[n] == ' '))
			return 1;
	return 0;
}

/* Splits args on spaces, "''" standing for an empty argument; returns argc. */
int	split_args(const char *args, char **argv) {
	static char	buf[1024];
	int			n = 0;
	char		*p;

	snprintf(buf, sizeof(buf), "%s", args);
	for (p = strtok(buf, " "); p && n < MAX_ARGS; p = strtok(NULL, " "))
		argv[n++] = strcmp(p, "''") ? p : "";
	argv[n] = NULL;
	return n;
}

/* ************************************************************************** */
/*                                running it                                  */
/* ************************************************************************** */

static void	append(char **buf, size_t *len, size_t *cap, const char *data, size_t n) {
	if (*len + n + 1 > *cap) {
		*cap = (*len + n + 1) * 2;
		if (!(*buf = realloc(*buf, *cap)))
			die("fairy: realloc");
	}
	memcpy(*buf + *len, data, n);
	*len += n;
	(*buf)[*len] = '\0';
}

static long	now_ms(void) {
	struct timespec	ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* A process of the group still alive: the dead ones reaped first */
static int	alive(pid_t group) {
	while (waitpid(-1, NULL, WNOHANG) > 0)
		;
	return kill(-group, 0) == 0;
}

/*
 * Runs prefix (a tool, or nothing), FAIRY_PROG, then args, in a process group
 * of its own: the philosophers of a bonus are its children. Stops it at the
 * deadline; once it exits, any process of its group still running is counted
 * (run->left), then killed.
 */
void	run_program(const char *const *prefix, const char *args, long deadline_ms, t_run *run) {
	char			*argv[MAX_ARGS + 16];
	int				out[2], err[2], n = 0, open_fds = 2, reaped = 0;
	long			start = now_ms(), exit_at = 0;
	size_t			cap[2] = {0, 0}, err_len = 0;
	char			chunk[65536];
	pid_t			pid;

	memset(run, 0, sizeof(*run));
	/* the orphans of the run come to us: reaped, they are no longer counted */
	prctl(PR_SET_CHILD_SUBREAPER, 1);
	for (; prefix && prefix[n]; n++)
		argv[n] = (char *)prefix[n];
	argv[n] = getenv("FAIRY_PROG");
	if (!argv[n])
		die("fairy: FAIRY_PROG not set");
	split_args(args, argv + n + 1);
	if (pipe(out) < 0 || pipe(err) < 0)
		die("fairy: pipe");
	fflush(NULL);
	if ((pid = fork()) < 0)
		die("fairy: fork");
	if (!pid) {
		setpgid(0, 0);
		prctl(PR_SET_PDEATHSIG, SIGKILL);
		dup2(out[1], STDOUT_FILENO);
		dup2(err[1], STDERR_FILENO);
		close(out[0]), close(out[1]), close(err[0]), close(err[1]);
		execvp(argv[0], argv);
		fprintf(stderr, "cannot run %s: %s\n", argv[0], strerror(errno));
		_exit(127);
	}
	setpgid(pid, pid);
	close(out[1]), close(err[1]);
	append(&run->out, &run->out_len, &cap[0], "", 0);
	append(&run->err, &err_len, &cap[1], "", 0);
	struct pollfd	fds[2] = {{out[0], POLLIN, 0}, {err[0], POLLIN, 0}};
	while (open_fds > 0 || !reaped) {
		struct rusage	ru;

		if (!reaped && wait4(pid, &run->status, WNOHANG, &ru) == pid) {
			reaped = 1;
			run->cpu_ms = (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000
				+ (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000;
			exit_at = now_ms();
			run->ms = exit_at - start;
		}
		/* Its group outlives it: give the output a moment, then count it */
		if (reaped && now_ms() - exit_at > 300 && open_fds > 0) {
			if (!run->timed_out && alive(pid))
				run->left = 1;
			kill(-pid, SIGKILL);
			exit_at = now_ms();
		}
		if (!reaped && now_ms() - start > deadline_ms && !run->timed_out) {
			run->timed_out = 1;
			run->ms = now_ms() - start;
			kill(-pid, SIGKILL);
		}
		if (open_fds == 0) {
			if (!reaped)
				usleep(1000);
			continue ;
		}
		if (poll(fds, 2, 20) <= 0)
			continue ;
		for (int i = 0; i < 2; i++) {
			if (fds[i].fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR)))
				continue ;
			ssize_t	got = read(fds[i].fd, chunk, sizeof(chunk));
			if (got > 0 && i == 0)
				append(&run->out, &run->out_len, &cap[0], chunk, got);
			else if (got > 0)
				append(&run->err, &err_len, &cap[1], chunk, got);
			else {
				close(fds[i].fd);
				fds[i].fd = -1;
				open_fds--;
			}
		}
	}
	if (!run->timed_out && alive(pid))	/* a child left behind, its output closed */
		run->left = 1;
	kill(-pid, SIGKILL);
	while (waitpid(-1, NULL, WNOHANG) > 0)
		;
}

void	free_run(t_run *run) {
	free(run->out);
	free(run->err);
}

/* ************************************************************************** */
/*                               the arguments                                */
/* ************************************************************************** */

/* The times of a run, in Codexion's terms: Philosophers' eat, sleep and the
 * meals count map to compile, debug and the compiles count. */
typedef struct s_params {
	int		n;
	long	burnout;
	long	work;
	long	rest;
	long	idle;		// refactor; nothing for a philosopher's thinking
	long	count;		// -1: none
	long	cooldown;
	int		fifo;
}	t_params;

static void	parse_params(const char *args, t_params *p) {
	char	*argv[MAX_ARGS + 1];
	int		argc = split_args(args, argv);

	memset(p, 0, sizeof(*p));
	p->count = -1;
	if (argc < 4)
		return ;
	p->n = atoi(argv[0]);
	p->burnout = atol(argv[1]);
	p->work = atol(argv[2]);
	p->rest = atol(argv[3]);
	if (g_philo) {
		if (argc > 4)
			p->count = atol(argv[4]);
		return ;
	}
	if (argc >= 7) {
		p->idle = atol(argv[4]);
		p->count = atol(argv[5]);
		p->cooldown = atol(argv[6]);
		p->fifo = argc > 7 && !strcmp(argv[7], "fifo");
	}
}

/* 50 threads or more on under a core for 25: the machine cannot be judged */
static int	too_few_cores(const char *args) {
	t_params	p;

	parse_params(args, &p);
	return p.n >= 50 && sysconf(_SC_NPROCESSORS_ONLN) * 25 < p.n;
}

/* How long the run should take at most, generously: the deadline is that
 * plus three seconds (three times as long on too few cores). */
long	expected_ms(const char *args, t_expect expect) {
	t_params	p;
	long		period;

	parse_params(args, &p);
	if (expect == REJECTS)
		return 1000;
	if (expect == KEEPS)
		return 1500;
	if (expect == BURNS || p.count < 0)
		return p.burnout + 500;
	period = p.work + p.rest + p.idle + p.cooldown;
	/* at most half of them work at once: a slow table takes rounds */
	return period * p.count * (p.n > 3 ? 2 : p.n) + p.burnout + 500;
}

/* ************************************************************************** */
/*                                 the log                                    */
/* ************************************************************************** */

enum { IDLE, WORK, REST, THINK };

typedef struct s_who {
	int		state;
	int		held;
	long	since;		// start of the current phase
	long	last;		// start of the last compile, 0 at start
	int		count;
	int		done;		// still compiling for the log, but done: its dongles are back
}	t_who;

/* The log being read: its lines and where we are in it. */
typedef struct s_reader {
	const char	*lines[3];	// the last three lines read, the current one last
	int			len[3];
	int			warned[8];	// a warning of each kind only once per run
}	t_reader;

static t_reader	g_r;
static long		g_late_max;	/* the latest a phase of this run ended, over its time */
static int		g_crowd;	/* 50 threads or more: a late wake-up is the machine's */
static int		g_unjudged;	/* a crowd, and under a core for 25 threads: upper bounds of time only warn */

/* Fails the run: the reason, then the lines that led to it. */
static void	fail_at(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
static void	fail_at(const char *fmt, ...) {
	va_list	ap;

	va_start(ap, fmt);
	fprintf(stderr, "↳ ");
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
	for (int i = 0; i < 3; i++)
		if (g_r.lines[i])
			fprintf(stderr, "  %s%.*s%s\n", i == 2 ? "" : DIM, g_r.len[i], g_r.lines[i], i == 2 ? "  ◀" : RESET);
	_exit(1);
}

/* warn_once <kind>: a warning, only the first time this kind shows in a run */
#define WARN_ONCE(kind, ...) do { if (!g_r.warned[kind]++) warning(__VA_ARGS__); } while (0)

/* The two dongles of a coder, numbered from 0: left, then right. */
static int	dongle(int id, int side, int n) {
	return side ? id % n : id - 1;
}

/*
 * A program releases its dongles, then says "is debugging": in between, a
 * neighbour may take them and say so first. Someone compiling for the log,
 * but whose time is up (and the cooldown after it), may thus have released:
 * settle counts it so, released as early as its time allows.
 */
static long	g_released[512];

static int	settle(t_who *w, int n, int id, long ts, const t_params *p) {
	t_who	*o = &w[id];

	if (o->state != WORK || o->done || ts < o->since + p->work + p->cooldown - 1)
		return 0;
	o->done = 1;
	o->held = 0;
	/* its earliest release: truncated milliseconds may make a compile end 2 ms early */
	g_released[dongle(id, 0, n) % 512] = o->since + p->work - 2;
	g_released[dongle(id, 1, n) % 512] = o->since + p->work - 2;
	return 1;
}

/* A neighbour who compiles has the dongle between them, both of them at a
 * table of two: what is left to take? Once it is done compiling, only the
 * cooldown forbids it. */
static void	check_neighbours(t_who *w, int n, int id, long ts, const t_params *p) {
	int	with[2], busy = 0, left = 2;

	for (int side = -1; side <= (n == 2 ? -1 : 1); side += 2) {
		int	other = (id - 1 + side + n) % n + 1;

		if (w[other].state == WORK && !w[other].done) {
			with[busy++] = other;
			left -= n == 2 ? 2 : 1;
		}
	}
	for (int i = 0; i < busy && w[id].held > left; i++) {
		if (settle(w, n, with[i], ts, p)) {
			left += n == 2 ? 2 : 1;
			with[i--] = with[--busy];
		} else if (p->cooldown > 0 && ts >= w[with[i]].since + p->work - 1)
			fail_at("takes a dongle released at %ld: its cooldown of %ld ms ends at %ld",
				w[with[i]].since + p->work, p->cooldown, w[with[i]].since + p->work + p->cooldown);
	}
	if (w[id].held > left && busy == 2)
		fail_at("takes a %s, while %ss %d and %d are %s with both of its own", g_words->thing, g_words->who,
			with[0], with[1], g_words->working);
	if (w[id].held > left)
		fail_at("takes the %s %s %d is %s with", g_words->thing, g_words->who, with[0], g_words->working);
}

/* Who may hold what: checked each time someone takes one. On a round table,
 * two neighbours share a dongle: together they hold at most three (two when
 * they are the only two). All of them hold at most n. In the bonus, the forks
 * are in the middle: n at most, and that is all. */
static void	check_holdings(t_who *w, int n, int id, long ts, const t_params *p) {
	int	total = 0;

	if (w[id].held > 2)
		fail_at("%s %d holds %d %ss", g_words->who, id, w[id].held, g_words->thing);
	if (n == 1 && w[id].held > 1)
		fail_at("%s 1 takes a second %s: there is only one on the table", g_words->who, g_words->thing);
	if (n > 1 && g_philo != 2)
		check_neighbours(w, n, id, ts, p);
	for (int side = -1; side <= 1 && g_philo != 2; side += 2) {
		int	other = (id - 1 + side + n) % n + 1;
		int	max = n == 2 ? 2 : 3;

		if (other != id && w[id].held + w[other].held > max)
			fail_at("%s %d and %s %d hold %d %ss: as neighbours, they share one", g_words->who, id,
				g_words->who, other, w[id].held + w[other].held, g_words->thing);
	}
	for (int i = 1; i <= n; i++)
		total += w[i].held;
	for (int i = 1; i <= n && total > n; i++)
		if (settle(w, n, i, ts, p))
			total -= 2;
	if (total > n)
		fail_at("%d %ss held at once: there are %d", total, g_words->thing, n);
}

/* A phase that ends: not shorter than asked (1 ms of rounding), and not much
 * longer (a warning: a late wake-up costs nobody a burnout here). */
static void	check_phase(const t_who *w, long ts, long asked, const char *what) {
	long	took = ts - w->since;

	if (took < asked - 1)
		fail_at("%s for %ld ms: %ld asked", what, took, asked);
	if (took - asked > g_late_max)
		g_late_max = took - asked;
	/* in a crowd, a late wake-up is the machine's */
	if (took > asked + 10 + g_slack && !g_crowd)
		WARN_ONCE(0, "%s for %ld ms, %ld asked: a sleep that wakes up late", what, took, asked);
}

static void	took_one(t_who *w, int n, int id, long ts, const t_params *p) {
	t_who	*me = &w[id];

	if (me->state == WORK)
		fail_at("takes a %s while %s", g_words->thing, g_words->working);
	if (me->state == REST && g_philo && ts - me->since >= p->rest - 1) {
		WARN_ONCE(1, "takes a fork right after sleeping, with no \"is thinking\" between");
		me->state = THINK;
	}
	if (me->state == REST)
		fail_at("takes a %s while %s", g_words->thing, g_philo ? "sleeping" : "debugging");
	/* a lower bound only: after refactoring, a coder waits for the dongles */
	if (!g_philo && me->state == THINK && !me->held && ts - me->since < p->idle - 1)
		fail_at("refactored for %ld ms: %ld asked", ts - me->since, p->idle);
	me->held++;
	check_holdings(w, n, id, ts, p);
}

/* Two coders share both dongles: the one who waited while the other compiled
 * asked first and has the nearest deadline, fifo and edf both serve it next.
 * With more coders, the log does not tell who waits for which dongle. One who
 * never compiled may have started late: two compiles are left to it. */
static void	check_turn(const t_who *w, int id, const t_params *p) {
	const t_who	*me = &w[id], *other = &w[3 - id];
	long		since = other->count ? other->since + p->idle : 0;

	if (other->last > me->last || me->count < (other->count ? 1 : 2))
		return ;
	if (other->count && (other->state != THINK || since > me->last + p->work - 2))
		return ;
	fail_at("compiles again, but coder %d has waited since %ld: the first to ask, and the nearest deadline",
		3 - id, since);
}

static void	works(t_who *w, int n, int id, long ts, const t_params *p) {
	t_who	*me = &w[id];

	if (n == 1)
		fail_at("%s 1 %s: there is a single %s on the table", g_words->who, g_words->working, g_words->thing);
	if (me->state == WORK)
		fail_at("%s twice in a row", g_words->working);
	if (me->held != 2)
		fail_at("%s holding %d %s%s", g_words->working, me->held, g_words->thing, me->held == 1 ? "" : "s");
	for (int side = -1; side <= 1 && g_philo != 2; side += 2) {
		int	other = (id - 1 + side + n) % n + 1;

		if (w[other].state == WORK)
			settle(w, n, other, ts, p);
		if (w[other].state == WORK && !w[other].done)
			fail_at("%s while %s %d is %s: they share a %s", g_words->working, g_words->who, other,
				g_words->working, g_words->thing);
	}
	for (int side = 0; side < 2 && p->cooldown > 0; side++) {
		long	rel = g_released[dongle(id, side, n) % 512];

		if (rel >= 0 && ts < rel + p->cooldown - 1)
			fail_at("compiles with a dongle released at %ld: its cooldown of %ld ms ends at %ld",
				rel, p->cooldown, rel + p->cooldown);
	}
	if (n == 2 && !g_philo)
		check_turn(w, id, p);
	me->state = WORK;
	me->since = me->last = ts;
	me->count++;
	me->done = 0;
}

static void	rests(t_who *w, int n, int id, long ts, const t_params *p) {
	t_who	*me = &w[id];

	if (me->state != WORK)
		fail_at("%s without %s first", g_philo ? "sleeping" : "debugging", g_words->working);
	check_phase(me, ts, p->work, g_philo ? "ate" : "compiled");
	if (!me->done) {
		g_released[dongle(id, 0, n) % 512] = ts;
		g_released[dongle(id, 1, n) % 512] = ts;
	}
	me->held = 0;
	me->done = 0;
	me->state = REST;
	me->since = ts;
}

static void	idles(t_who *w, int id, long ts, const t_params *p) {
	t_who	*me = &w[id];

	if (g_philo) {
		if (me->state == REST)
			check_phase(me, ts, p->rest, "slept");
		else if (me->state == WORK)
			fail_at("thinking while eating");
		else if (me->held)
			WARN_ONCE(2, "\"is thinking\" while holding a fork");
	} else if (me->state != REST)
		fail_at("refactoring without debugging first");
	else
		check_phase(me, ts, p->rest, "debugged");
	me->state = THINK;
	me->since = ts;
}

/* A burnout announced: after the deadline, and within 10 ms of it (plus this
 * machine's tolerance, with a warning). */
static void	burns(const t_who *w, int id, long ts, const t_params *p) {
	long	due = w[id].last + p->burnout;

	if (ts < due - 1 - g_slack)
		fail_at("%s at %ld: its last %s started at %ld, it had until %ld", g_words->end, ts,
			g_philo ? "meal" : "compile", w[id].last, due);
	if (ts > due + 10 + g_slack && g_unjudged)
		WARN_ONCE(6, "%s announced %ld ms after the fact: %d %ss on %ld cores, too few to judge (a core for 25)",
			g_words->end, ts - due, (int)p->n, g_words->who, sysconf(_SC_NPROCESSORS_ONLN));
	else if (ts > due + 10 + g_slack)
		fail_at("%s announced %ld ms after the fact (at %ld, due at %ld): 10 ms at most",
			g_words->end, ts - due, ts, due);
	if (ts > due + 10)
		WARN_ONCE(3, "%s announced %ld ms after the fact: over the 10 ms, within this machine's tolerance (%.1f ms)",
			g_words->end, ts - due, g_slack);
}

/* Someone past their deadline by more than the subject and the tolerance
 * allow, and nobody said so */
static void	check_overdue(const t_who *w, int n, long ts, int except, const t_params *p) {
	for (int i = 1; i <= n; i++) {
		/* done with its count: a philosopher may stop eating there */
		if (p->count > 0 && w[i].count >= p->count)
			continue ;
		if (i != except && ts - w[i].last > p->burnout + 10 + g_slack && g_unjudged) {
			WARN_ONCE(7, "%s %d should have %s at %ld, still nothing at %ld: %d %ss on %ld cores, too few to judge",
				g_words->who, i, g_words->end, w[i].last + p->burnout, ts, p->n, g_words->who,
				sysconf(_SC_NPROCESSORS_ONLN));
			return ;
		}
		if (i != except && ts - w[i].last > p->burnout + 10 + g_slack)
			fail_at("%s %d should have %s at %ld (last %s at %ld): at %ld, no word of it",
				g_words->who, i, g_words->end, w[i].last + p->burnout, g_philo ? "meal" : "compile",
				w[i].last, ts);
	}
}

/* One log line: "<ms> <id> <what>", nothing else */
static int	parse_line(const char *l, int len, long *ts, int *id, const char **what) {
	char	*end;

	if (len == 0 || !isdigit((unsigned char)*l))
		return 0;
	*ts = strtol(l, &end, 10);
	if (*end != ' ' || !isdigit((unsigned char)end[1]))
		return 0;
	*id = strtol(end + 1, &end, 10);
	if (*end != ' ')
		return 0;
	*what = end + 1;
	return 1;
}

static int	is(const char *what, int len, const char *word) {
	return (int)strlen(word) == len && !strncmp(what, word, len);
}

/* Reads the whole log of a run against what the run must show. */
void	check_log(const char *args, t_expect expect, int tight, const t_run *run) {
	t_params	p;
	t_who		*w;
	const char	*l = run->out, *e, *what;
	long		ts, prev = 0, burnt_at = -1;
	int			id, burnt = 0, len, wlen;

	parse_params(args, &p);
	if (p.n >= 50 && g_slack_heavy > g_slack)
		g_slack = g_slack_heavy;	/* in the test's own process: for this run only */
	memset(&g_r, 0, sizeof(g_r));
	g_late_max = 0;
	g_crowd = p.n >= 50;
	g_unjudged = g_crowd && sysconf(_SC_NPROCESSORS_ONLN) * 25 < p.n;
	for (int i = 0; i < 512; i++)
		g_released[i] = -1;
	if (!(w = calloc(p.n + 1, sizeof(*w))))
		die("fairy: calloc");
	for (; *l; l = *e ? e + 1 : e) {
		e = strchr(l, '\n');
		if (!e && run->timed_out)
			break ;		/* cut short when the tester stopped it */
		if (!e)
			e = l + strlen(l);
		len = e - l;
		g_r.lines[0] = g_r.lines[1], g_r.len[0] = g_r.len[1];
		g_r.lines[1] = g_r.lines[2], g_r.len[1] = g_r.len[2];
		g_r.lines[2] = l, g_r.len[2] = len;
		if (burnt)
			fail_at("a line after the %s: the simulation must stop", g_philo ? "death" : "burnout");
		if (!parse_line(l, len, &ts, &id, &what))
			fail_at("not a log line: \"<timestamp_in_ms> <%s> <state>\" expected", g_words->who);
		wlen = e - what;
		if (id < 1 || id > p.n)
			fail_at("%s %d: they are numbered from 1 to %d", g_words->who, id, p.n);
		if (ts < prev)
			WARN_ONCE(4, "timestamps go back, from %ld to %ld: the time is not taken under the print lock", prev, ts);
		prev = ts;
		if (is(what, wlen, g_words->end)) {
			burns(w, id, ts, &p);
			burnt = id, burnt_at = ts;
		}
		check_overdue(w, p.n, ts, burnt, &p);
		if (burnt)
			continue ;
		if (is(what, wlen, g_words->take))
			took_one(w, p.n, id, ts, &p);
		else if (is(what, wlen, g_words->work))
			works(w, p.n, id, ts, &p);
		else if (is(what, wlen, g_words->rest))
			rests(w, p.n, id, ts, &p);
		else if (is(what, wlen, g_words->idle))
			idles(w, id, ts, &p);
		else
			fail_at("unknown state: \"%s\", \"%s\", \"%s\", \"%s\" or \"%s\" expected", g_words->take,
				g_words->work, g_words->rest, g_words->idle, g_words->end);
	}
	memset(&g_r.lines, 0, sizeof(g_r.lines));
	/* someone eats or dies within time_to_die: 100 ms more for the start */
	if (expect == KEEPS && !burnt && run->ms - prev > p.burnout + 100)
		fail_at("silent after %ld, until the tester stopped it at %ld: someone must eat or die in between",
			prev, run->ms);
	if (expect == BURNS && !burnt)
		fail_at("nobody %s: with these times, someone must", g_words->end);
	if ((expect == LIVES || expect == KEEPS) && burnt) {
		if (p.fifo)
			warning("%s %d %s at %ld, with times this loose: the subject promises that nobody does under edf only",
				g_words->who, burnt, g_words->end, burnt_at);
		else if (tight && g_slack > 3)
			warning("%s %d %s at %ld: a margin of 10 ms or less, on a machine this noisy (%.1f ms)",
				g_words->who, burnt, g_words->end, burnt_at, g_slack);
		/* with many threads, the run's own phases tell whether the machine kept
		 * up; and a core for 25 threads at least (200 on 8, as at 42) */
		else if (tight && p.n >= 50 && g_late_max > 10)
			warning("%s %d %s at %ld: a margin of 10 ms, and this machine could not keep %d %ss to their times"
				" (a phase %ld ms late)", g_words->who, burnt, g_words->end, burnt_at, p.n, g_words->who, g_late_max);
		else if (g_unjudged)
			warning("%s %d %s at %ld: %d %ss on %ld cores: it takes a core for 25 to judge",
				g_words->who, burnt, g_words->end, burnt_at, p.n, g_words->who, sysconf(_SC_NPROCESSORS_ONLN));
		else
			fail_at("%s %d %s at %ld: with these times, nobody should%s", g_words->who, burnt, g_words->end,
				burnt_at, tight ? " (a margin of 10 ms)" : "");
	}
	if (expect == LIVES && !burnt && p.count > 0 && !run->timed_out) {
		for (int i = 1; i <= p.n; i++)
			if (w[i].count > p.count + 2)
				WARN_ONCE(5, "%s %d %s %d times for a count of %ld: does it stop as soon as everyone has?",
					g_words->who, i, g_philo ? "ate" : "compiled", w[i].count, p.count);
		for (int i = 1; i <= p.n; i++)
			if (w[i].count < p.count)
				fail_at("stopped before every %s %s %ld times: %s %d %s %d time%s", g_words->who,
					g_philo ? "ate" : "compiled", p.count, g_words->who, i,
					g_philo ? "ate" : "compiled", w[i].count, w[i].count == 1 ? "" : "s");
	}
	free(w);
}

/* ************************************************************************** */
/*                    a log that is not quite the subject's                   */
/* ************************************************************************** */

/* The next line of a text, without its colour codes ("\e[1;92m"), in line:
 * returns its length there, -1 if it held nothing but codes, -2 at the end.
 * codes, if any, is where the first of them starts. */
static int	plain_line(const char **text, char *line, size_t size, const char **codes) {
	const char	*l = *text, *end = l + strcspn(l, "\n");
	int			n = 0, coded = 0;

	if (!*l)
		return -2;
	*text = end + (*end == '\n');
	for (; l < end; l++) {
		if (*l == '\033' && l[1] == '[') {
			if (codes && !*codes)
				*codes = l;
			for (l += 2, coded = 1; l < end && (*l < '@' || *l > '~'); l++)
				;
		} else if (n + 1 < (int)size)
			line[n++] = *l;
	}
	line[n] = '\0';
	return n || !coded ? n : -1;
}

/* The state a line tells of, in the subject's words, whatever its own:
 * "0 1 has taken the dongle 4" is "has taken a dongle". NULL if none. */
static const char	*loose_state(const char *line, long *ts, int *id) {
	static const char *const	keys[2][5] = {
		{"taken", "compiling", "debugging", "refactoring", "burn"},
		{"taken", "eating", "sleeping", "thinking", "died"}};
	const char *const			words[] = {g_words->take, g_words->work, g_words->rest, g_words->idle, g_words->end};
	char						*end;

	line += strspn(line, " [(");
	if (!isdigit((unsigned char)*line))
		return NULL;
	*ts = strtol(line, &end, 10);
	end += strcspn(end, "0123456789");
	if (!*end)
		return NULL;
	*id = strtol(end, &end, 10);
	for (int i = 0; i < 5; i++)
		if (strstr(end, keys[g_philo != 0][i]))
			return words[i];
	return NULL;
}

/* The log without its colour codes. If the words are not the subject's either
 * (g_loose is 2), in the subject's, without the lines that tell of no state. */
static void	reword(t_run *run) {
	char		line[512], right[128], *out = NULL;
	const char	*text = run->out, *state;
	size_t		len = 0, cap = 0;
	long		ts;
	int			n, id;

	append(&out, &len, &cap, "", 0);
	while ((n = plain_line(&text, line, sizeof(line) - 1, NULL)) != -2) {
		if (*g_loose == 1 && n >= 0) {
			if (text[-1] == '\n')
				line[n++] = '\n';
			append(&out, &len, &cap, line, n);
		} else if (n > 0 && (state = loose_state(line, &ts, &id)))
			append(&out, &len, &cap, right, snprintf(right, sizeof(right), "%ld %d %s\n", ts, id, state));
	}
	free(run->out);
	run->out = out;
	run->out_len = len;
}

/* The first lines of stderr, indented, under a failure */
static void	show_err(const t_run *run) {
	const char	*text = run->err;
	char		line[512];
	int			n, shown = 0;

	while (shown < 4 && (n = plain_line(&text, line, sizeof(line), NULL)) != -2)
		if (n > 0 && ++shown)
			fprintf(stderr, "  %s\n", line);
}

/* Every line of a few runs, word for word. A difference is told once, here:
 * the other tests then read the log as if it were right (g_loose), and judge
 * what it says. Colours alone only warn: a terminal does not show the codes. */
void	check_format(const char *const *args) {
	char		line[512], right[128], words[2048] = "", other[600] = "", code[32] = "";
	const char	*text, *codes = NULL, *state, *told[5] = {NULL};
	size_t		len = 0;
	long		ts;
	int			n, id, lines = 0, foreign = 0;
	t_run		run;

	for (; *args; args++) {
		run_shown(*args, BURNS, 5000, &run);
		text = run.out;
		while ((n = plain_line(&text, line, sizeof(line), &codes)) != -2) {
			if (codes && !*code)
				snprintf(code, sizeof(code), "\\e%.*s", (int)strcspn(codes + 1, "m") + 1, codes + 1);
			if (n == -1)
				continue ;
			if (!(state = loose_state(line, &ts, &id))) {
				if (!foreign++)
					snprintf(other, sizeof(other), "%s", line);
				continue ;
			}
			lines++;
			snprintf(right, sizeof(right), "%ld %d %s", ts, id, state);
			if (!strcmp(line, right))
				continue ;
			for (n = 0; told[n] && told[n] != state; n++)
				;
			if (told[n])
				continue ;
			told[n] = state;
			len += snprintf(words + len, sizeof(words) - len, "  \"%.200s\" for \"%s\"\n", line, right);
		}
		if (!lines && !args[1]) {
			fprintf(stderr, "↳ no log in what it prints: \"<timestamp_in_ms> <%s> <state>\" expected\n", g_words->who);
			show_err(&run);
			_exit(1);
		}
		free_run(&run);
	}
	*g_loose = *words || foreign ? 2 : *code != '\0';
	if (*words)
		fprintf(stderr, "↳ not the subject's words:\n%s", words);
	if (foreign)
		fprintf(stderr, "↳ a line the subject does not have: \"%s\"\n", other);
	if (*code)
		warning("colour codes in the log (%s...): a terminal hides them, a file or a script does not", code);
	if (*g_loose == 2) {
		fprintf(stderr, "  " DIM "told once: the other tests read the log as if it were right" RESET "\n");
		_exit(1);
	}
}

/* A line of the simulation in the output, coloured or not */
static int	has_log_line(const char *out) {
	char	line[512];
	long	ts;
	int		id, n;

	while ((n = plain_line(&out, line, sizeof(line), NULL)) != -2)
		if (n > 0 && loose_state(line, &ts, &id))
			return 1;
	return 0;
}

/* Through a pipe, printf keeps its lines until the exit, and a process killed
 * loses them: a philosopher of the bonus, a run the tester stops. Those write
 * line by line, as on a terminal. Not the others: among 200 threads, a write
 * per line under the print lock costs more than the 10 ms of margin. */
void	run_shown(const char *args, t_expect expect, long deadline_ms, t_run *run) {
	static const char *const	line_by_line[] = {"stdbuf", "-oL", NULL};

	run_program(g_philo == 2 || expect == KEEPS ? line_by_line : NULL, args, deadline_ms, run);
	if (*g_loose)
		reword(run);
}

/* How the run ended, against what was expected. */
void	check_ending(const char *args, t_expect expect, const t_run *run) {
	if (WIFSIGNALED(run->status) && !run->timed_out) {
		fprintf(stderr, "↳ crashed: %s\n", strsignal(WTERMSIG(run->status)));
		show_err(run);
		_exit(1);
	}
	if (WIFEXITED(run->status) && WEXITSTATUS(run->status) == 127 && strstr(run->err, "cannot run"))
		fail("%.*s", (int)strcspn(run->err, "\n"), run->err);
	if (run->left)
		fail("processes still running after the program exited: each must stop, killed or not");
	if (expect == REJECTS) {
		if (run->timed_out)
			fail("still running after %ld ms: invalid arguments must be refused", run->ms);
		if (has_log_line(run->out))
			fail("runs the simulation: invalid arguments must be refused");
		if (WEXITSTATUS(run->status) == 0)
			warning("exit status 0: an error usually gives another one");
		if (!*run->out && !*run->err)
			warning("refused without a word: say what is wrong");
		return ;
	}
	if (!*run->out && (expect == KEEPS || !run->timed_out)) {
		if (!run->timed_out && (*run->err || WEXITSTATUS(run->status)))
			fprintf(stderr, "↳ refuses these arguments, though they are valid (exit status %d)\n", WEXITSTATUS(run->status));
		else
			fprintf(stderr, "↳ nothing on the standard output in %ld ms\n", run->ms);
		show_err(run);
		_exit(1);
	}
	if (expect == KEEPS) {
		if (!run->timed_out && !strstr(run->out, g_words->end))
			fail("stopped by itself after %ld ms: with no count, only a %s ends it", run->ms,
				g_philo ? "death" : "burnout");
		return ;
	}
	if (run->timed_out && too_few_cores(args)) {
		warning("still running after %ld ms: on %ld cores, too few to judge (a core for 25 threads)",
			run->ms, sysconf(_SC_NPROCESSORS_ONLN));
		return ;
	}
	if (run->timed_out)
		fail("still running after %ld ms%s: %s", run->ms, run->ms <= 3000 ? " (cut short since a run hung)" : "",
			expect == BURNS
			? "it must stop once someone burns out (a deadlock, or a thread nobody stops?)"
			: "it must stop once everyone is done (a deadlock?)");
}

/* ************************************************************************** */
/*                     semaphores the bonus leaves behind                     */
/* ************************************************************************** */

/* The named semaphores in /dev/shm, as "sem.a sem.b ", in buf */
static void	semaphores(char *buf, size_t size) {
	DIR				*d = opendir("/dev/shm");
	struct dirent	*e;
	size_t			n = 0;

	buf[0] = '\0';
	while (d && (e = readdir(d)))
		if (!strncmp(e->d_name, "sem.", 4) && n + strlen(e->d_name) + 2 < size)
			n += snprintf(buf + n, size - n, "%s ", e->d_name);
	if (d)
		closedir(d);
}

/* The semaphores a run created and did not unlink: named in a warning, then
 * unlinked, so that the next run starts clean. */
static void	check_semaphores(const char *before) {
	char	after[65536], left[8192] = "", path[300];
	size_t	n = 0;
	int		count = 0;

	semaphores(after, sizeof(after));
	for (char *s = strtok(after, " "); s; s = strtok(NULL, " ")) {
		char	key[300];

		snprintf(key, sizeof(key), "%s ", s);
		/* "sem.XXXXXX": glibc's temporary file, from a process killed inside sem_open */
		if (strstr(before, key) || (strlen(s) == 10 && strspn(s + 4, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == 6))
			continue ;
		if (count++ < 3)
			n += snprintf(left + n, sizeof(left) - n, "%s%s", n ? ", " : "", s + 4);
		snprintf(path, sizeof(path), "/dev/shm/%s", s);
		unlink(path);
	}
	if (count > 3)
		snprintf(left + n, sizeof(left) - n, " and %d more", count - 3);
	if (count)
		warning("semaphores left in /dev/shm: %s (sem_unlink once they are open)", left);
}

/* The core's counters (defined again below, the same: a tentative definition) */
static int	g_count[3];

/* Failures so far, not counting warnings: the ladder stops at the first */
int	fairy_failures(void) {
	return g_count[1];
}

/* When someone burnt out in this run, -1 if nobody did */
static long	burnt_at(const t_run *run) {
	const char	*end = strstr(run->out, g_words->end);

	while (end && end > run->out && end[-1] != '\n')
		end--;
	return end ? atol(end) : -1;
}

/* Runs a test again, twice at most, while someone burns out among 50 threads
 * or more with a margin of 10 ms: one late wake-up is the machine's, the same
 * end three times in a row the program's. */
static void	run_again(const t_test *t, long deadline, t_run *run) {
	long	at = burnt_at(run), first = at;
	int		runs = 1;

	if (!t->tight || t->expect != LIVES || atoi(t->args) < 50)
		return ;
	for (; at >= 0 && runs < 3; runs++) {
		free_run(run);
		run_shown(t->args, t->expect, deadline, run);
		at = burnt_at(run);
	}
	if (first >= 0 && at < 0)
		warning("someone %s at %ld, in %d run%s of %d: among %d threads, a late wake-up uses up the 10 ms of margin",
			g_words->end, first, runs - 1, runs > 2 ? "s" : "", runs, atoi(t->args));
}

/* A test: its function, or a run of the program checked against expect */
static void	run_test(const t_test *t) {
	char	before[65536] = "";
	t_run	run;
	long	deadline;

	g_current = t;
	if (t->fn) {
		t->fn();
		return ;
	}
	deadline = t->expect == KEEPS ? (t->ms ? t->ms : expected_ms(t->args, KEEPS))
		: expected_ms(t->args, t->expect) + 3000;
	if (too_few_cores(t->args))
		deadline *= 3;
	/* once a run hung, the next ones get 3 s: a deadlock costs the run once */
	if (*g_hung && deadline > 3000 && t->expect != KEEPS)
		deadline = 3000;
	if (g_philo == 2)
		semaphores(before, sizeof(before));
	run_shown(t->args, t->expect, deadline, &run);
	run_again(t, deadline, &run);
	if (run.timed_out && t->expect != KEEPS)
		*g_hung = 1;
	if (g_philo == 2)
		check_semaphores(before);
	check_ending(t->args, t->expect, &run);
	if (t->expect != REJECTS)
		check_log(t->args, t->expect, t->tight, &run);
	free_run(&run);
}

/* ═══════════════════════════════ fairy core ═══════════════════════════════ */
/* Identical in the four fairy testers (libft, printf, gnl, codexion): every  */
/* test runs in a child process, so a crash or an infinite loop only fails    */
/* that test. What the child writes (fail and warning lines, sanitizer        */
/* reports, glibc's own "double free" messages) is shown under the test when  */
/* it did not pass.                                                           */

/* Every test is printed: run.sh shows a line tagged VERBOSE_ONLY with -v only
 * (and in the trace of --log), one tagged DEFAULT_ONLY without -v only. */
#define VERBOSE_ONLY	"\001"
#define DEFAULT_ONLY	"\002"

static int	g_count[3];	/* tests passed, failed, passed with warnings */
static int	g_warned;	/* in the child: warning() was called */
static int	g_timeout = TEST_TIMEOUT;	/* 1 second once a test hung */
int			g_lenient = 0;	/* outside the subject: a failure only warns */
static const char	*g_tag = "";	/* starts each line printed */

void	die(const char *what) {
	perror(what);
	exit(EXIT_FAILURE);
}

static void	vreport(const char *tag, const char *fmt, va_list ap) {
	fprintf(stderr, "%s ", tag);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
}

/* Fails the running test: reason shown under it. */
void	fail(const char *fmt, ...) {
	va_list	ap;

	va_start(ap, fmt);
	vreport("↳", fmt, ap);
	va_end(ap);
	_exit(1);
}

/* Flags something debatable: the test still passes, the reason is shown. */
void	warning(const char *fmt, ...) {
	va_list	ap;

	va_start(ap, fmt);
	vreport("⚠", fmt, ap);
	va_end(ap);
	g_warned = 1;
}

/*
 * Runs one test in a child: 0 passed, 1 failed, 2 warned. Its output in log.
 * The child may not write files past OUTPUT_LIMIT: an endless output stops
 * there instead of filling the disk.
 */
static int	fork_test(const t_test *t, char *log, size_t size) {
	static int	fd = -1;
	pid_t		pid;
	int			status;
	ssize_t		n;
	size_t		len;

	if (fd < 0) {
		FILE	*f = tmpfile();

		if (!f)
			die("fairy: tmpfile");
		fd = fileno(f);
	}
	if (ftruncate(fd, 0) < 0 || lseek(fd, 0, SEEK_SET) < 0)
		die("fairy: tmpfile");
	fflush(NULL);
	pid = fork();
	if (pid < 0)
		die("fairy: fork");
	if (!pid) {
		setrlimit(RLIMIT_FSIZE, &(struct rlimit){OUTPUT_LIMIT, OUTPUT_LIMIT});
		dup2(fd, STDOUT_FILENO);
		dup2(fd, STDERR_FILENO);
		alarm(g_timeout);
		run_test(t);
		_exit(g_warned ? 2 : 0);
	}
	if (waitpid(pid, &status, 0) < 0)
		die("fairy: waitpid");
	n = pread(fd, log, size - 1, 0);
	len = n > 0 ? (size_t)n : 0;
	log[len] = '\0';
	if (WIFEXITED(status))
		return WEXITSTATUS(status) == 2 ? 2 : WEXITSTATUS(status) != 0;
	if (WTERMSIG(status) == SIGXFSZ)
		snprintf(log + len, size - len, "↳ wrote more than %d MB: endless output?\n", OUTPUT_LIMIT >> 20);
	else if (WTERMSIG(status) != SIGALRM)
		snprintf(log + len, size - len, "↳ crashed: %s\n", strsignal(WTERMSIG(status)));
	else {
		snprintf(log + len, size - len, "↳ timeout after %ds (infinite loop?)%s\n", g_timeout,
			g_timeout == TEST_TIMEOUT ? "" : ", cut short since a test hung");
		g_timeout = 1;
	}
	return 1;
}

void	section(const char *title) {
	int	n = WIDTH - 4;

	for (const char *c = title; *c; c++)	/* columns, not bytes: "·" takes two */
		n -= (*c & 0xC0) != 0x80;
	printf("%s\n%s" DIM "──" RESET " " BOLD "%s" RESET " " DIM, g_tag, g_tag, title);
	for (int i = 0; i < (n > 3 ? n : 3); i++)
		fputs("─", stdout);
	puts(RESET);
}

/* A sanitizer report, as print_log sums it up: what, where it starts in the
 * project's code, and where the memory involved was allocated or freed. */
typedef struct s_asan {
	char	kind[128];		/* heap-buffer-overflow, SEGV... */
	char	access[64];		/* WRITE of size 1 */
	char	at[2][512];		/* the faulting frame in the project, its caller there */
	char	region[256];	/* 0 bytes to the right of 1-byte region */
	char	origin[16];		/* allocated, freed */
	char	from[512];		/* the first project frame of that second stack */
	char	hint[128];
	char	file[256];		/* on the stack: the file of the variable's frame */
	int		stack;			/* 1 in the faulting stack, 2 in the second, 3 past it */
	int		frame;			/* on the stack: 1 before the variable's frame, 2 after */
}	t_asan;

/* under: path is in dir */
static int	under(const char *path, const char *dir) {
	size_t	n = dir ? strlen(dir) : 0;

	return n && !strncmp(path, dir, n) && path[n] == '/';
}

/* project_frame: a sanitizer stack line ("#0 0x4cf155 in fn /path/f.c:27:12")
 * as "fn (f.c:27)" when it is the project's code: a source under the current
 * directory (the project) or in a copy of it under FAIRY_TMP, outside the
 * tester. 0 otherwise. */
static int	project_frame(const char *line, char *out, size_t size) {
	static char	cwd[4096];
	const char	*tmp = getenv("FAIRY_TMP");
	char		fn[256];
	char		path[4096];
	const char	*l;
	char		*rel;
	char		*p;

	/* the path may hold spaces: it runs to the end of the line */
	if (!(l = strstr(line, " in ")) || sscanf(l + 4, "%255s", fn) != 1)
		return 0;
	l += 4 + strlen(fn);
	if (*l != ' ' || l[1] != '/')
		return 0;
	snprintf(path, sizeof(path), "%s", l + 1);
	if ((!*cwd && !getcwd(cwd, sizeof(cwd))) || under(path, getenv("FAIRY_TESTER_DIR")))
		return 0;
	if (under(path, cwd))
		rel = path + strlen(cwd) + 1;
	else if (under(path, tmp) && (rel = strchr(path + strlen(tmp) + 1, '/')))
		rel++;		/* past the copy's own directory */
	else
		return 0;
	p = strrchr(rel, '/');
	if ((p = strchr(p ? p : rel, ':')) && (p = strchr(p + 1, ':')))
		*p = '\0';		/* the column */
	snprintf(out, size, "%s (%s)", fn, rel);
	return 1;
}

/* On the stack, the variable the access missed, from its line in the report
 * ("[32, 43) 'buf' (line 16) <== Memory access at offset 43 overflows this
 * variable"): "overflows 'buf' (ft_itoa.c:16)". */
static void	asan_variable(t_asan *a, const char *l, const char *p) {
	const char	*name = strchr(l, '\'');
	const char	*end = name ? strchr(name + 1, '\'') : NULL;
	const char	*verb = p + strspn(p, "0123456789 ");
	int			line = 0;

	if (!end || end > p)
		return ;
	if (!strncmp(verb, "is ", 3))
		verb += 3;
	sscanf(end + 1, " (line %d)", &line);
	snprintf(a->region, sizeof(a->region), "%.*s '%.*s'", (int)(strstr(verb, " this") ? strstr(verb, " this") - verb : 0),
		verb, (int)(end - name - 1), name + 1);
	if (line && a->file[0])
		snprintf(a->region + strlen(a->region), sizeof(a->region) - strlen(a->region), " (%s:%d)", a->file, line);
}

/* Reads one line of a sanitizer report into a. */
static void	asan_line(t_asan *a, const char *l) {
	char		frame[512];
	const char	*p;
	const char	*q;

	if ((p = strstr(l, "AddressSanitizer: ")) && !a->kind[0]) {
		p += 18;
		snprintf(a->kind, sizeof(a->kind), "%.*s", (int)strcspn(p, " (:"), p);
		if (!strncmp(p, "attempting ", 11))
			snprintf(a->kind, sizeof(a->kind), "%.*s", (int)strcspn(p + 11, " (:") + 11, p);
	} else if (!strncmp(l, "READ of size", 12) || !strncmp(l, "WRITE of size", 13))
		snprintf(a->access, sizeof(a->access), "%.*s", (int)(strstr(l, " at ") ? strstr(l, " at ") - l : (long)strlen(l)), l);
	else if (!strncmp(l, "The signal is caused by a ", 26))
		snprintf(a->access, sizeof(a->access), "%.*s", (int)strcspn(l + 26, " "), l + 26);
	else if (!strncmp(l, "Hint: ", 6))
		snprintf(a->hint, sizeof(a->hint), "%s", l + 6);
	else if ((p = strstr(l, " is located ")) && !a->region[0]) {
		p += 12;
		if (!strncmp(p, "in stack of ", 12)) {	/* the frame and its variables follow */
			a->frame = 1;
			a->stack = 3;
			snprintf(a->region, sizeof(a->region), "on the stack");
		} else if ((q = strstr(p, " defined in '"))) {	/* "... 'g' defined in 'f.c:3:13' (0x...)" */
			char	where[256];
			char	*col;

			snprintf(where, sizeof(where), "%.*s", (int)strcspn(q + 13, "'"), q + 13);
			if ((col = strrchr(where, ':')) && col != strchr(where, ':'))
				*col = '\0';
			snprintf(a->region, sizeof(a->region), "%.*s (%s)", (int)(q - p), p, where);
		} else {	/* without the addresses: " [0x..., 0x...)" */
			q = strstr(p, " [");
			snprintf(a->region, sizeof(a->region), "%.*s", (int)(q ? q - p : (long)strlen(p)), p);
		}
	} else if (a->frame == 1 && l[strspn(l, " ")] == '#') {
		a->frame = 2;
		if (project_frame(l, frame, sizeof(frame)) && (p = strchr(frame, '(')) && (q = strrchr(p, ':')))
			snprintf(a->file, sizeof(a->file), "%.*s", (int)(q - p - 1), p + 1);
	} else if (a->frame && (p = strstr(l, "<== Memory access at offset ")))
		asan_variable(a, l, p + 28);
	else if (strstr(l, "allocated by thread") || strstr(l, "freed by thread")) {
		if (a->stack < 2 && !strstr(l, "previously"))
			snprintf(a->origin, sizeof(a->origin), "%s", strstr(l, "freed by") ? "freed" : "allocated");
		a->stack = a->stack < 2 && a->origin[0] ? 2 : 3;
	} else if (l[strspn(l, " ")] == '#') {
		if (!a->stack)
			a->stack = 1;
		if (!project_frame(l, frame, sizeof(frame)))
			return ;
		if (a->stack == 1 && !a->at[0][0])
			strcpy(a->at[0], frame);
		else if (a->stack == 1 && !a->at[1][0] && strncmp(frame, a->at[0], strcspn(a->at[0], " ") + 1))
			strcpy(a->at[1], frame);
		else if (a->stack == 2 && !a->from[0])
			strcpy(a->from, frame);
	}
}

/* Prints the summary of a sanitizer report, or one line if it is the error
 * printed just before: same kind, same faulting line, same allocation (a bug
 * often fails many tests the same way, on blocks of other sizes). */
static void	asan_print(const t_asan *a) {
	static char	last[2048];
	char		key[2048];
	char		s[2048];
	int			n;

	snprintf(key, sizeof(key), "%s|%s|%s|%s|%s", a->kind, a->access, a->at[0], a->origin, a->from);
	if (!strcmp(key, last)) {
		printf("%s     ↳ AddressSanitizer: the same error as above\n", g_tag);
		return ;
	}
	strcpy(last, key);
	n = snprintf(s, sizeof(s), "↳ AddressSanitizer: %s%s%s\n", a->kind, a->access[0] ? ", " : "", a->access);
	if (a->at[0][0])
		n += snprintf(s + n, sizeof(s) - n, "  at %s%s%s\n", a->at[0], a->at[1][0] ? ", called from " : "", a->at[1]);
	else
		n += snprintf(s + n, sizeof(s) - n, "  outside the project's code\n");
	if (a->region[0] || a->from[0])
		n += snprintf(s + n, sizeof(s) - n, "  %s%s%s%s%s\n", a->region, a->region[0] && a->from[0] ? " " : "",
			a->from[0] ? a->origin : "", a->from[0] ? " at " : "", a->from);
	if (a->hint[0])
		snprintf(s + n, sizeof(s) - n, "  %s\n", a->hint);
	for (char *l = s, *e; *l; l = e + 1) {
		e = strchr(l, '\n');
		printf("%s     %.*s\n", g_tag, (int)(e - l), l);
	}
	if (getenv("FAIRY_SANITIZER_LOG"))
		printf("%s       " DIM "full reports: %s" RESET "\n", g_tag, getenv("FAIRY_SANITIZER_LOG"));
}

/* Appends a test's whole output to FAIRY_SANITIZER_LOG in a single write: the
 * test binaries run in parallel, and append to the same file. */
static void	save_report(const char *title, const char *name, const char *log) {
	static char	buf[16384 + 1024];
	const char	*path = getenv("FAIRY_SANITIZER_LOG");
	FILE		*f;
	int			n;

	if (!path || !(f = fopen(path, "a")))
		return ;
	n = snprintf(buf, sizeof(buf), "═══ %s · %s\n\n%s\n", title, name, log);
	if (n > (int)sizeof(buf) - 1)
		n = sizeof(buf) - 1;
	setvbuf(f, NULL, _IONBF, 0);
	fwrite(buf, 1, n, f);
	fclose(f);
}

/* Prints a test's output indented, without the "==pid==" prefixes and the
 * "=====" rulers; a sanitizer report summed up (asan_print), -v included: the
 * whole report goes to FAIRY_SANITIZER_LOG. */
static void	print_log(const char *title, const char *name, const char *log) {
	t_asan		a;
	int			in_asan = 0;
	char		line[1024];
	const char	*end;
	const char	*p;

	if (strstr(log, "ERROR: AddressSanitizer: "))
		save_report(title, name, log);
	for (; *log; log = *end ? end + 1 : end) {
		end = strchr(log, '\n');
		if (!end)
			end = log + strlen(log);
		p = log + strspn(log, "=");
		if (p == end)
			continue ;
		if (p - log == 2 && isdigit(*p) && *(p += strspn(p, "0123456789")) == '=' && p[1] == '=')
			log = p + 2 + (p[2] == ' ');
		if (!in_asan && !strncmp(log, "ERROR: AddressSanitizer: ", 25)) {
			memset(&a, 0, sizeof(a));
			in_asan = 1;
		}
		if (in_asan) {
			snprintf(line, sizeof(line), "%.*s", (int)(end - log), log);
			if (!strncmp(line, "SUMMARY: ", 9)) {
				asan_print(&a);
				return ;
			}
			asan_line(&a, line);
			continue ;
		}
		if (!strncmp(log, "Shadow bytes around", 19))
			return ;
		printf("%s     %.*s\n", g_tag, (int)(end - log), log);
	}
	if (in_asan)		/* cut short: no SUMMARY line */
		asan_print(&a);
}

/* Runs a group of tests and prints them all: a test that passed is for -v
 * only. The title goes once in each view, above the first test it shows. */
void	run_group(const char *title, const t_test *tests, size_t n) {
	static const char	*tags[] = {GREEN "[OK]", RED "[KO]", YELLOW "[OK]", YELLOW "[KO]"};
	static char			log[16384];
	int					titled = 0;	/* 1 in the -v view, 2 in both */
	int					res;

	for (size_t i = 0; i < n; i++) {
		res = fork_test(&tests[i], log, sizeof(log));
		if (res == 1 && g_lenient)
			res = 3;
		g_count[res == 3 ? 2 : res]++;
		if (!titled || (titled == 1 && res)) {
			g_tag = !res ? VERBOSE_ONLY : titled ? DEFAULT_ONLY : "";
			section(title);
			titled = res ? 2 : 1;
		}
		g_tag = res ? "" : VERBOSE_ONLY;
		printf("%s%s" RESET " %s\n", g_tag, tags[res], tests[i].name);
		print_log(title, tests[i].name, log);
	}
	g_tag = "";
}

/* Hands the counts to run.sh; returns the binary's exit status: 0, 1 or 2. */
int	fairy_summary(void) {
	const char	*path = getenv("FAIRY_STATS");
	FILE		*f = path ? fopen(path, "a") : NULL;

	if (f) {
		fprintf(f, "%d %d %d\n", g_count[0] + g_count[2], g_count[1], g_count[2]);
		fclose(f);
	}
	return g_count[1] ? 1 : g_count[2] ? 2 : 0;
}

/* ══════════════════════════════ end of core ═══════════════════════════════ */
