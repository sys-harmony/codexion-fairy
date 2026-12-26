#include "codexion_fairy.h"

/*
 * What a run shows: its log read line by line against the subject's rules,
 * a log not quite worded as the subject's, and how the run ended. The checks
 * that hold whatever the machine fail; the upper bounds of time get the
 * subject's 10 ms plus g_slack, the tolerance run.sh measured (calib.c).
 */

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

/* This machine's cores, or as many as FAIRY_CORES says (the selftest's CI has
 * too few to judge a crowd) */
static long	cores(void) {
	const char	*s = getenv("FAIRY_CORES");

	return s && atol(s) > 0 ? atol(s) : sysconf(_SC_NPROCESSORS_ONLN);
}

/* 50 threads or more on under a core for 25: the machine cannot be judged */
int	too_few_cores(const char *args) {
	t_params	p;

	parse_params(args, &p);
	return p.n >= 50 && cores() * 25 < p.n;
}

/* How long the run should take at most, generously: the deadline is that
 * plus three seconds (three times as long on too few cores). */
long	expected_ms(const char *args, t_expect expect) {
	t_params	p;
	long		period;

	parse_params(args, &p);
	if (expect == REJECTS || expect == ENDS)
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
static long		g_fed;		/* when the last one to reach its count is through with it */
static int		g_crowd;	/* 50 threads or more: a late wake-up is the machine's */
static char		g_excuse[128];	/* why upper bounds of time only warn in this run, if they do: a
								 * crowd, with a margin of 10 ms or on under a core for 25 threads */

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
 * settle counts it so. When a dongle was released, g_released, is thus when
 * its compile was due to end, not when the log says so.
 */
static long	g_released[512];

static int	settle(t_who *w, int n, int id, long ts, const t_params *p) {
	t_who	*o = &w[id];

	if (o->state != WORK || o->done || ts < o->since + p->work + p->cooldown - 1)
		return 0;
	o->done = 1;
	o->held = 0;
	g_released[dongle(id, 0, n) % 512] = o->since + p->work;
	g_released[dongle(id, 1, n) % 512] = o->since + p->work;
	return 1;
}

/* Is this dongle in its cooldown? With 3 ms to spare: truncated milliseconds
 * may make a compile end 2 ms early, and the cooldown 1 ms short. */
static int	cooling(int d, long ts, const t_params *p) {
	return p->cooldown > 0 && g_released[d % 512] >= 0 && ts < g_released[d % 512] + p->cooldown - 3;
}

/* A neighbour who compiles has the dongle between them, both of them at a
 * table of two, and one in its cooldown is nobody's: what is left to take?
 * Once the neighbour is done compiling, only the cooldown forbids it. */
static void	check_neighbours(t_who *w, int n, int id, long ts, const t_params *p) {
	int		with[2], busy = 0, left = 2;
	long	rel = -1;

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
	/* never one that a neighbour compiles with: it was past its cooldown then */
	for (int side = 0; side < 2; side++) {
		if (!cooling(dongle(id, side, n), ts, p))
			continue ;
		rel = g_released[dongle(id, side, n) % 512];
		left--;
	}
	if (w[id].held > left && rel >= 0)
		fail_at("takes a dongle released at %ld: its cooldown of %ld ms ends at %ld", rel, p->cooldown,
			rel + p->cooldown);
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

#define OVER_MAX	1000

/* The median of n overruns, counted by their length: half last that or more */
static long	median(const int *count, int n) {
	long	ms = 0;

	for (int seen = count[0]; n && seen * 2 < n; seen += count[ms])
		ms++;
	return ms;
}

/*
 * At an even table, neighbours take turns: from a meal to the next, a round
 * needs two meals, or its own phases when they last longer. All it takes over
 * that comes off the margin, a little at every round: time spent thinking that
 * such a table does not need, or sleeps too long. Nobody dies of it among 4;
 * among 200, there is nothing left for a late wake-up.
 */
static int	g_rounds[OVER_MAX + 1];	/* how many took so many ms over that */

static long	shortest_round(const t_params *p) {
	long	turns = 2 * (p->work + p->cooldown), own = p->work + p->rest + p->idle;

	return turns > own ? turns : own;
}

static void	note_round(long took, const t_params *p) {
	long	over = took - shortest_round(p);

	g_rounds[over < 0 ? 0 : over > OVER_MAX ? OVER_MAX : over]++;
}

/* Enough rounds for a median that no late wake-up moves: the drift run */
static void	check_rounds(const t_params *p) {
	long	least = shortest_round(p), over;
	int		n = 0;

	for (int i = 0; i <= OVER_MAX; i++)
		n += g_rounds[i];
	over = median(g_rounds, n);
	if (n < 50 || g_crowd || p->n % 2 || over <= g_slack || over * 4 <= p->burnout - least)
		return ;
	warning("half the rounds take %ld ms or more, for %ld at least: %ld of the %ld ms of margin are lost each time"
		" (time spent %s at an even table, or sleeps too long?)", least + over, least, over, p->burnout - least,
		g_philo ? "thinking" : "waiting");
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
	for (int side = 0; side < 2; side++) {
		long	rel = g_released[dongle(id, side, n) % 512];

		if (cooling(dongle(id, side, n), ts, p))
			fail_at("compiles with a dongle released at %ld: its cooldown of %ld ms ends at %ld",
				rel, p->cooldown, rel + p->cooldown);
	}
	if (n == 2 && !g_philo)
		check_turn(w, id, p);
	if (me->count)
		note_round(ts - me->last, p);
	me->state = WORK;
	me->since = me->last = ts;
	me->done = 0;
	if (++me->count == p->count)
		g_fed = ts + p->work;
}

static void	rests(t_who *w, int n, int id, long ts, const t_params *p) {
	t_who	*me = &w[id];

	if (me->state != WORK)
		fail_at("%s without %s first", g_philo ? "sleeping" : "debugging", g_words->working);
	check_phase(me, ts, p->work, g_philo ? "ate" : "compiled");
	if (!me->done) {
		g_released[dongle(id, 0, n) % 512] = me->since + p->work;
		g_released[dongle(id, 1, n) % 512] = me->since + p->work;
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
	if (ts > due + 10 + g_slack && *g_excuse)
		WARN_ONCE(6, "%s announced %ld ms after the fact: %s", g_words->end, ts - due, g_excuse);
	else if (ts > due + 10 + g_slack)
		fail_at("%s announced %ld ms after the fact (at %ld, due at %ld): 10 ms at most",
			g_words->end, ts - due, ts, due);
	else if (ts > due + 10)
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
		if (i != except && ts - w[i].last > p->burnout + 10 + g_slack && *g_excuse) {
			WARN_ONCE(7, "%s %d should have %s at %ld, still nothing at %ld: %s", g_words->who, i, g_words->end,
				w[i].last + p->burnout, ts, g_excuse);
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

/*
 * Someone burnt out in a crowd, with a margin of 10 ms: the machine, or the
 * program? A thread that wakes up late now and then leaves the median of the
 * phases alone; a program whose sleeps are all too long does not. g_over is how
 * long after the time asked half the compiles end, or half the debugs, the
 * worse of the two (g_over_rest: the debugs); in the best of the runs noted, so
 * that a machine that stalls once does not count. A phase still going on at the
 * end counts once it is over its time.
 */
static long	g_over;
static int	g_over_rest;

void	note_overrun(const char *args, const t_run *run) {
	static int	noted, count[2][OVER_MAX + 1];
	int			n[2] = {0, 0}, id, state;
	long		ts = 0, over, rest;
	const char	*what;
	t_params	p;
	t_who		*w;

	parse_params(args, &p);
	memset(count, 0, sizeof(count));
	if (!(w = calloc(p.n + 1, sizeof(*w))))
		die("fairy: calloc");
	for (const char *l = run->out, *e; *l; l = *e ? e + 1 : e) {
		e = l + strcspn(l, "\n");
		if (!parse_line(l, e - l, &ts, &id, &what) || id < 1 || id > p.n)
			continue ;
		state = is(what, e - what, g_words->work) ? WORK : is(what, e - what, g_words->rest) ? REST
			: is(what, e - what, g_words->end) ? w[id].state : IDLE;
		if (state == w[id].state)
			continue ;
		if (w[id].state == WORK || w[id].state == REST) {
			over = ts - w[id].since - (w[id].state == WORK ? p.work : p.rest);
			count[w[id].state == REST][over < 0 ? 0 : over > OVER_MAX ? OVER_MAX : over]++;
			n[w[id].state == REST]++;
		}
		w[id].state = state;
		w[id].since = ts;
	}
	for (id = 1; id <= p.n; id++) {
		over = ts - w[id].since - (w[id].state == WORK ? p.work : p.rest);
		if ((w[id].state != WORK && w[id].state != REST) || over <= 0)
			continue ;
		count[w[id].state == REST][over > OVER_MAX ? OVER_MAX : over]++;
		n[w[id].state == REST]++;
	}
	free(w);
	over = median(count[0], n[0]);
	rest = median(count[1], n[1]);
	if (!noted++ || (rest > over ? rest : over) < g_over) {
		g_over_rest = rest > over;
		g_over = g_over_rest ? rest : over;
	}
}

/* The simulation is over at end: so is the program, within a second. One that
 * sleeps in one go does not see the end, and the exit waits for it. */
static void	check_exit(long end, const char *what, const t_run *run) {
	if (!run->timed_out && run->ms - end > 1000)
		warning("exits %ld ms after %s at %ld: a long sleep in one go does not see that it is over",
			run->ms - end, what, end);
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
	memset(g_rounds, 0, sizeof(g_rounds));
	g_fed = 0;
	g_crowd = p.n >= 50;
	*g_excuse = '\0';
	if (too_few_cores(args))
		snprintf(g_excuse, sizeof(g_excuse), "%d %ss on %ld cores, too few to judge (a core for 25)", p.n,
			g_words->who, cores());
	else if (g_crowd && tight)
		snprintf(g_excuse, sizeof(g_excuse), "among %d %ss, late wake-ups or %ss taken late use up the 10 ms of margin",
			p.n, g_words->who, g_words->thing);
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
	if (tight)
		check_rounds(&p);
	if (expect == BURNS && !burnt)
		fail_at("nobody %s: with these times, someone must", g_words->end);
	if (expect == BURNS)
		check_exit(burnt_at, g_philo ? "the death" : "the burnout", run);
	if ((expect == LIVES || expect == KEEPS) && burnt) {
		*g_beaten = g_crowd;
		if (p.fifo)
			warning("%s %d %s at %ld, with times this loose: the subject promises that nobody does under edf only",
				g_words->who, burnt, g_words->end, burnt_at);
		/* two phases in a row, 5 ms too long each: the margin is lost on any machine */
		else if (tight && g_over > 5 + g_slack && !too_few_cores(args))
			fail_at("%s %d %s at %ld, in three runs of three: half the %s last %ld ms or more, for %ld asked",
				g_words->who, burnt, g_words->end, burnt_at, g_philo ? (g_over_rest ? "sleeps" : "meals")
				: g_over_rest ? "debugs" : "compiles", (g_over_rest ? p.rest : p.work) + g_over,
				g_over_rest ? p.rest : p.work);
		else if (tight && g_slack > 3)
			warning("%s %d %s at %ld: a margin of 10 ms or less, on a machine this noisy (%.1f ms)",
				g_words->who, burnt, g_words->end, burnt_at, g_slack);
		else if (*g_excuse)
			warning("%s %d %s at %ld%s: %s", g_words->who, burnt, g_words->end, burnt_at,
				tight ? ", in three runs of three" : "", g_excuse);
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
		check_exit(g_fed, g_philo ? "the last meal asked, over" : "the last compile asked, over", run);
	}
	free(w);
}

/*
 * What no schedule excuses, however slow a thread is: a death right after that
 * philosopher started to eat. The monitor read their last meal, gave the lock
 * back, and declared them dead on what was no longer true. Right after: within
 * a quarter of time_to_die, as a slow thread may itself say late that it eats.
 */
void	check_order(const char *args, const t_run *run) {
	t_params	p;
	long		*ate, ts;
	const char	*what;
	int			id;

	parse_params(args, &p);
	memset(&g_r, 0, sizeof(g_r));
	if (!(ate = calloc(p.n + 1, sizeof(*ate))))
		die("fairy: calloc");
	for (const char *l = run->out, *e; (e = strchr(l, '\n')); l = e + 1) {
		if (!parse_line(l, e - l, &ts, &id, &what) || id < 1 || id > p.n)
			continue ;
		for (int i = 0; i < 2; i++)
			g_r.lines[i] = g_r.lines[i + 1], g_r.len[i] = g_r.len[i + 1];
		g_r.lines[2] = l, g_r.len[2] = e - l;
		if (is(what, e - what, g_words->work))
			ate[id] = ts;
		if (!is(what, e - what, g_words->end))
			continue ;
		if (ate[id] && ts - ate[id] < p.burnout / 4)
			fail_at("%s %d %s %ld ms after it started %s: the lock must be held from the check to the %s",
				g_words->who, id, g_words->end, ts - ate[id], g_words->working, g_philo ? "death" : "burnout");
		break ;
	}
	free(ate);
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
 * "0 1 has taken the dongle 4", or "\t0\t1\thas taken a dongle", is "has
 * taken a dongle". NULL if none. */
static const char	*loose_state(const char *line, long *ts, int *id) {
	static const char *const	keys[2][5] = {
		{"taken", "compiling", "debugging", "refactoring", "burn"},
		{"taken", "eating", "sleeping", "thinking", "died"}};
	const char *const			words[] = {g_words->take, g_words->work, g_words->rest, g_words->idle, g_words->end};
	char						*end;

	line += strspn(line, " \t[(");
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
void	reword(t_run *run) {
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

/* A line as shown in a message: its tabs written \t, a terminal turns them
 * into spaces */
static const char	*visible(const char *line, char *out, size_t size) {
	size_t	n = 0;

	for (; *line && n + 3 < size; line++) {
		if (*line == '\t')
			out[n++] = '\\', out[n++] = 't';
		else
			out[n++] = *line;
	}
	out[n] = '\0';
	return out;
}

/* Every line of a few runs, word for word. A difference is told once, here:
 * the other tests then read the log as if it were right (g_loose), and judge
 * what it says. Colours alone only warn: a terminal does not show the codes. */
void	check_format(const char *const *args) {
	char		line[512], right[128], shown[256], words[2048] = "", other[600] = "", code[32] = "";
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
				if (!foreign++ || !*other)	// an empty line only if all are
					visible(line, other, sizeof(other));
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
			len += snprintf(words + len, sizeof(words) - len, "  \"%.200s\" for \"%s\"\n", visible(line, shown, sizeof(shown)), right);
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
	if (foreign && *other)
		fprintf(stderr, "↳ a line the subject does not have: \"%s\"\n", other);
	else if (foreign)
		fprintf(stderr, "↳ empty lines: the subject has none\n");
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
	if (expect == ENDS) {
		if (run->timed_out)
			fail("still running after %ld ms: with a count of zero, it is over before it starts", run->ms);
		if (WEXITSTATUS(run->status) == 0 && *run->err)
			warning("exit status 0 with a message on stderr: an error usually gives another one");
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
			run->ms, cores());
		return ;
	}
	if (run->timed_out)
		fail("still running after %ld ms%s: %s", run->ms, run->ms <= 3000 ? " (cut short since a run hung)" : "",
			expect == BURNS
			? "it must stop once someone burns out (a deadlock, or a thread nobody stops?)"
			: "it must stop once everyone is done (a deadlock?)");
}
