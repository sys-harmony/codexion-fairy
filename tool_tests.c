#include "codexion_fairy.h"

/*
 * The program under a tool that watches its threads, FAIRY_TOOL:
 *   tsan      ThreadSanitizer (a copy built with -fsanitize=thread)
 *   helgrind  Valgrind's Helgrind
 *   drd       Valgrind's DRD
 *   asan      AddressSanitizer (a copy built with -fsanitize=address)
 * A data race, a lock order that can deadlock, a mutex misused fail; a
 * condition signalled without its mutex only warns (legal, often a bug). The
 * tools slow the program down: the log is not checked here, only the tool's
 * reports, a crash, and that it stops. Each report is summed up where it
 * starts in the project's code; all of them go to FAIRY_THREADS_LOG.
 */

#define MAX_ISSUES	16

typedef struct s_issue {
	char	kind[128];
	char	where[600];
	int		warn;
	int		times;
}	t_issue;

static t_issue	g_issues[MAX_ISSUES];
static int		g_n;
static char		g_cwd[4096];

/* ************************************************************************** */
/*                                  frames                                    */
/* ************************************************************************** */

/* A source of the project: under the current directory, not the tester's */
static int	project_path(const char *path) {
	const char	*tester = getenv("FAIRY_TESTER_DIR");
	size_t		n = strlen(g_cwd);

	if (tester && !strncmp(path, tester, strlen(tester)) && path[strlen(tester)] == '/')
		return 0;
	return !strncmp(path, g_cwd, n) && path[n] == '/';
}

/* "fn (file.c:12)" from a function name and "/abs/path/file.c:12[:col]" */
static int	frame(const char *fn, int fn_len, const char *loc, int loc_len, char *out, size_t size) {
	char	path[4096];
	char	*col;

	snprintf(path, sizeof(path), "%.*s", loc_len, loc);
	if (!project_path(path))
		return 0;
	if ((col = strrchr(path, ':')) && strchr(path, ':') != col && isdigit((unsigned char)col[1])) {
		char	*line = col - 1;

		while (line > path && isdigit((unsigned char)*line))
			line--;
		if (*line == ':')
			*col = '\0';	/* file:line:col: drop the column */
	}
	snprintf(out, size, "%.*s (%s)", fn_len, fn, path + strlen(g_cwd) + 1);
	return 1;
}

/* A ThreadSanitizer frame: "    #1 fn /abs/f.c:12:5 (prog+0x1234)" */
static int	tsan_frame(const char *l, char *out, size_t size) {
	const char	*fn, *loc, *end;

	l += strspn(l, " ");
	if (*l != '#')
		return 0;
	fn = l + strcspn(l, " ") + 1;
	loc = fn + strcspn(fn, " ");
	if (*loc != ' ' || loc[1] != '/')
		return 0;
	loc++;
	end = strstr(loc, " (");
	return frame(fn, strcspn(fn, " "), loc, end ? (int)(end - loc) : (int)strlen(loc), out, size);
}

/* A Valgrind frame: "   by 0x10AF13: fn (/abs/f.c:58)" */
static int	vg_frame(const char *l, char *out, size_t size) {
	const char	*fn, *loc, *end;

	l += strspn(l, " ");
	if (strncmp(l, "at 0x", 5) && strncmp(l, "by 0x", 5))
		return 0;
	if (!(fn = strstr(l, ": ")))
		return 0;
	fn += 2;
	if (!(loc = strstr(fn, " (/")) || !(end = strrchr(loc, ')')))
		return 0;
	return frame(fn, loc - fn, loc + 2, end - loc - 2, out, size);
}

/* ************************************************************************** */
/*                                  issues                                    */
/* ************************************************************************** */

static int	cmp_str(const void *a, const void *b) {
	return strcmp(*(char *const *)a, *(char *const *)b);
}

/* The parts of where in order: the two sides of a race or of a lock order
 * come in either order, depending on which thread the tool caught first */
static void	sort_parts(char *where, size_t size) {
	char	copy[600], *parts[8];
	int		n = 0;
	size_t	len = 0;

	snprintf(copy, sizeof(copy), "%s", where);
	for (char *p = copy, *sep; p && n < 8; p = sep ? sep + strlen(" · ") : NULL) {
		if ((sep = strstr(p, " · ")))
			*sep = '\0';
		parts[n++] = p;
	}
	qsort(parts, n, sizeof(*parts), cmp_str);
	where[0] = '\0';
	for (int i = 0; i < n; i++)
		len += snprintf(where + len, size - len, "%s%s", i ? " · " : "", parts[i]);
}

/* Records an issue: kind, and the project frames of its stacks, joined */
static void	add(const char *kind, const char *where_in, int warn) {
	char	where[600];

	snprintf(where, sizeof(where), "%s", where_in);
	sort_parts(where, sizeof(where));
	for (int i = 0; i < g_n; i++) {
		if (!strcmp(g_issues[i].kind, kind) && !strcmp(g_issues[i].where, where)) {
			g_issues[i].times++;
			return ;
		}
	}
	if (g_n == MAX_ISSUES)
		return ;
	snprintf(g_issues[g_n].kind, sizeof(g_issues[g_n].kind), "%s", kind);
	snprintf(g_issues[g_n].where, sizeof(g_issues[g_n].where), "%s", where);
	g_issues[g_n].warn = warn;
	g_issues[g_n++].times = 1;
}

/* Adds "label fn (f.c:12)" to where: the first project frame of a stack */
static void	where_add(char *where, size_t size, const char *label, const char *fr) {
	size_t	n = strlen(where);

	if (n > 0 && strstr(where, fr))
		return ;	/* the same line on both sides */
	snprintf(where + n, size - n, "%s%s%s%s", n ? " · " : "", label, *label ? " at " : "at ", fr);
}

/* Prints the issues: failures first; returns 1 if one fails, 2 if one warns */
static int	report(const char *tool) {
	const char	*log = getenv("FAIRY_THREADS_LOG");
	int			worst = 0;

	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < g_n; i++) {
			if (g_issues[i].warn != pass)
				continue ;
			fprintf(stderr, "%s %s: %s%s\n", pass ? "⚠" : "↳", tool, g_issues[i].kind,
				g_issues[i].times > 1 ? " (more than once)" : "");
			fprintf(stderr, "  %s\n", *g_issues[i].where ? g_issues[i].where : "outside the project's code");
			worst = worst == 1 ? 1 : pass ? 2 : 1;
		}
	}
	if (worst && log)
		fprintf(stderr, "  " DIM "full reports: %s" RESET "\n", log);
	return worst;
}

/* Appends a report to FAIRY_THREADS_LOG in a single write (parallel runs) */
static void	save(const char *title, const char *text) {
	const char	*path = getenv("FAIRY_THREADS_LOG");
	size_t		n = strlen(title) + strlen(text) + 16;
	char		*buf = malloc(n);
	int			fd;

	if (!path || !buf || (fd = open(path, O_WRONLY | O_APPEND | O_CREAT, 0644)) < 0) {
		free(buf);
		return ;
	}
	n = snprintf(buf, n, "═══ %s\n\n%s\n", title, text);
	if (write(fd, buf, n) < 0)
		perror(path);
	close(fd);
	free(buf);
}

/* ************************************************************************** */
/*                             ThreadSanitizer                                */
/* ************************************************************************** */

/* Its report: "WARNING: ThreadSanitizer: <kind> (pid=...)", then stacks, each
 * under a line ending in ':' ("Write of size 4 at 0x... by thread T2:"). Or
 * "ERROR: ThreadSanitizer: SEGV on ...", then one stack: it catches the signal,
 * and the program just exits with 66. */
static void	parse_tsan(const char *err) {
	char		kind[128] = "", where[600] = "", label[32] = "", fr[600], line[1024];
	int			in = 0, have = 0;	/* in: 1 in a warning, 2 in a crash */
	const char	*crash;

	for (const char *l = err; *l; l += strcspn(l, "\n") + (l[strcspn(l, "\n")] == '\n')) {
		snprintf(line, sizeof(line), "%.*s", (int)strcspn(l, "\n"), l);
		if (!strncmp(line, "WARNING: ThreadSanitizer: ", 26)) {
			snprintf(kind, sizeof(kind), "%.*s", (int)(strstr(line, " (pid") ? strstr(line, " (pid") - line - 26
				: (long)strlen(line + 26)), line + 26);
			where[0] = '\0', in = 1;
		} else if ((crash = strstr(line, "ERROR: ThreadSanitizer: "))) {
			snprintf(kind, sizeof(kind), "crashed, %.*s", (int)strcspn(crash + 24, " "), crash + 24);
			where[0] = label[0] = '\0', in = 2, have = 0;
		} else if (in && !strncmp(line, "SUMMARY: ThreadSanitizer", 24)) {
			/* a thread left unjoined warns; signal-unsafe calls are the tool's own concern */
			if (!strstr(kind, "signal-unsafe"))
				add(kind, where, strstr(kind, "thread leak") != NULL);
			in = 0;
		} else if (in == 1 && line[0] == ' ' && line[strlen(line) - 1] == ':' && !strstr(line, "    #")) {
			const char	*w = line + strspn(line, " ");

			/* "Write of size", "Previous read of size", "Mutex M1 acquired here" */
			if (!strncmp(w, "Previous ", 9))
				w += 9;
			if (!strncmp(w, "Atomic ", 7))
				w += 7;
			snprintf(label, sizeof(label), "%.*s", (int)strcspn(w, " "), w);
			for (char *c = label; *c; c++)
				*c = tolower((unsigned char)*c);
			if (!strcmp(label, "mutex"))
				snprintf(label, sizeof(label), "lock");
			/* the accesses and the locks taken; not where things were created */
			if (strstr(w, "created") || (strcmp(label, "write") && strcmp(label, "read") && strcmp(label, "lock")))
				label[0] = '\0';
			have = 0;
		} else if (in && !have && (label[0] || in == 2) && tsan_frame(line, fr, sizeof(fr))) {
			where_add(where, sizeof(where), label, fr);
			have = 1;
		}
	}
}

/* ************************************************************************** */
/*                              Helgrind, DRD                                 */
/* ************************************************************************** */

/* The errors the two tools report: the start of the line, kind, warn only */
static const struct {
	const char	*start;
	const char	*kind;
	int			warn;
}	g_vg_errors[] = {
	{"Possible data race during ", "data race", 0},
	{"This conflicts with a previous ", NULL, 0},				/* the other side of a race */
	{"Conflicting load by", "data race", 0},
	{"Conflicting store by", "data race", 0},
	{"lock order \"", "lock order violated: a potential deadlock", 0},
	{"pthread_cond_{signal,broadcast}: dubious", "condition signalled without its mutex held", 1},
	{"Probably a race condition: condition variable", "condition signalled without its mutex held", 1},
	{"unlocked a not-locked lock", "a mutex unlocked while not locked", 0},
	{"Mutex not locked by calling thread", "a mutex unlocked while not locked", 0},
	{"currently held by thread", "a mutex unlocked by another thread than its owner", 0},
	{"Attempt to re-lock a non-recursive lock", "a mutex locked twice: a deadlock", 0},
	{"Recursive locking not allowed", "a mutex locked twice: a deadlock", 0},
	{"pthread_mutex_destroy of a locked mutex", "a locked mutex destroyed", 0},
	{"Destroying locked mutex", "a locked mutex destroyed", 0},
	{"Exiting thread still holds", "a thread exits holding a mutex", 0},
	{"Mutex still locked at thread exit", "a thread exits holding a mutex", 0},
	{"called with un-held mutex", "a condition waited on without its mutex", 0},
	{"called with mutex held by a different thread", "a condition waited on without its mutex", 0},
	{"is not a mutex", "not a mutex", 0},
	{"pthread_mutex_destroy with invalid argument", "a mutex destroyed that is not one", 0},
	{"uninitialised", "a mutex or condition used before its init", 0},
};

/* Valgrind's log, without "==pid== ". A record starts at a line naming an
 * error and runs to the next (blank lines inside); under each line that
 * introduces a stack (the access, the other access, the lock orders), the
 * first frame in the project's code. A record whose first frames are inside
 * pthread_cond_wait is glibc's own (a known false positive of Helgrind with
 * recent glibc): skipped. */
static void	parse_vg(const char *text) {
	char		line[1024], fr[600], where[600] = "", label[32] = "";
	const char	*kind = NULL, *next;
	int			warn = 0, in_lib = 1, glibc = 0, want = 0;

	for (const char *l = text; ; l += strcspn(l, "\n") + 1) {
		int	len = strcspn(l, "\n");

		if (*l == '=' && strstr(l, "== ") && strstr(l, "== ") - l < len)
			len -= strstr(l, "== ") + 3 - l, l = strstr(l, "== ") + 3;
		snprintf(line, sizeof(line), "%.*s", len, l);
		next = NULL;
		for (size_t i = 0; *line && line[0] != ' ' && i < ARRAY_SIZE(g_vg_errors); i++)
			if (strstr(line, g_vg_errors[i].start)) {
				next = g_vg_errors[i].kind ? g_vg_errors[i].kind : "";
				if (*next)
					warn = g_vg_errors[i].warn;
				break ;
			}
		if (!*l || (next && *next) || !strncmp(line, "---", 3) || !strncmp(line, "HEAP SUMMARY", 12)
			|| !strncmp(line, "ERROR SUMMARY", 13)) {
			if (kind && !glibc)
				add(kind, where, kind == g_vg_errors[5].kind ? 1 : warn);
			kind = next && *next ? next : NULL, where[0] = '\0', glibc = 0, in_lib = 1;
			if (!*l)
				return ;
		}
		if (!kind || !*line)
			continue ;
		if (!strncmp(line, "Locks held", 10))
			continue ;
		if (line[0] != ' ') {	/* a line that introduces a stack, or not */
			if (next)
				snprintf(label, sizeof(label), "%s", strstr(line, " write ") || strstr(line, "store")
					? "write" : strstr(line, " read ") || strstr(line, "load") ? "read" : "");
			else
				snprintf(label, sizeof(label), "%s", strstr(line, "order") || strstr(line, "acquisition") ? "lock" : "");
			want = next || label[0];
			in_lib = 1;
			continue ;
		}
		if (in_lib && (strstr(line, "pthread_cond_wait") || strstr(line, "pthread_cond_timedwait")))
			glibc = 1;
		if (want && vg_frame(line, fr, sizeof(fr))) {
			where_add(where, sizeof(where), label, fr);
			in_lib = 0, want = 0;
		}
	}
}

/* ************************************************************************** */
/*                                 the runs                                   */
/* ************************************************************************** */

static const char	*g_tool;
static const char	*g_args;

static void	under_tool(void) {
	static const char	*helgrind[] = {"valgrind", "--tool=helgrind", "--fullpath-after=", NULL, NULL};
	static const char	*drd[] = {"valgrind", "--tool=drd", "--check-stack-var=yes", "--fullpath-after=", NULL, NULL};
	static const char	*tsan[] = {"setarch", NULL, "-R", NULL};
	const char			**prefix = NULL;
	char				logopt[256], path[] = "/tmp/codexion-fairy.vgXXXXXX", *text = NULL, title[256];
	t_run				run;
	int					fd = -1, worst;

	if (!strcmp(g_tool, "helgrind") || !strcmp(g_tool, "drd")) {
		prefix = !strcmp(g_tool, "drd") ? drd : helgrind;
		if ((fd = mkstemp(path)) < 0)
			die("fairy: mkstemp");
		snprintf(logopt, sizeof(logopt), "--log-file=%s", path);
		prefix[prefix == drd ? 4 : 3] = logopt;
	} else if (!strcmp(g_tool, "tsan") && (tsan[1] = getenv("FAIRY_NOASLR")) && *tsan[1])
		prefix = tsan;
	/* a second at most on an idle machine; a deadlock costs the long wait once */
	run_program(prefix, g_args, *g_hung ? 10000 : 30000, &run);
	*g_hung |= run.timed_out;
	snprintf(title, sizeof(title), "%s · %s", g_tool, g_args);
	if (fd >= 0) {
		struct stat	st;

		if (fstat(fd, &st) == 0 && (text = calloc(1, st.st_size + 1)) && pread(fd, text, st.st_size, 0) >= 0)
			parse_vg(text);
		close(fd);
		unlink(path);
	} else if (!strcmp(g_tool, "tsan"))
		parse_tsan(run.err);
	if (strstr(run.err, "FATAL: ThreadSanitizer")) {
		warning("ThreadSanitizer could not start: this run was NOT checked");
		_exit(2);
	}
	if (!strcmp(g_tool, "asan") && strstr(run.err, "ERROR: AddressSanitizer")) {
		fputs(run.err, stderr);		/* the core sums it up */
		_exit(1);
	}
	if (g_n > 0)
		save(title, text ? text : run.err);
	free(text);
	worst = report(!strcmp(g_tool, "tsan") ? "ThreadSanitizer" : !strcmp(g_tool, "helgrind") ? "Helgrind"
		: !strcmp(g_tool, "drd") ? "DRD" : "AddressSanitizer");
	if (worst == 1)
		_exit(1);
	if (run.timed_out)
		fail("still running after %ld s under %s: a deadlock, or a thread nobody stops?", run.ms / 1000, g_tool);
	if (WIFSIGNALED(run.status))
		fail("crashed under %s: %s", g_tool, strsignal(WTERMSIG(run.status)));
	if (run.left)
		fail("processes still running after the program exited");
	free_run(&run);
	if (worst == 2)
		_exit(2);
}

static void	codexion_1(void) { g_args = "4 2000 50 50 50 2 10 edf"; under_tool(); }
static void	codexion_2(void) { g_args = "4 2000 50 50 50 2 10 fifo"; under_tool(); }
static void	codexion_3(void) { g_args = "1 300 50 50 50 2 0 fifo"; under_tool(); }
static void	codexion_4(void) { g_args = "4 260 200 50 50 3 0 edf"; under_tool(); }
/* Philosophers: nothing under 60 ms, which its evaluation sheet forbids */
static void	philo_1(void) { g_args = "4 2000 60 60 2"; under_tool(); }
static void	philo_2(void) { g_args = "1 300 60 60"; under_tool(); }
static void	philo_3(void) { g_args = "4 260 200 60 3"; under_tool(); }

static const t_test	g_codexion[] = {
	{"4 2000 50 50 50 2 10 edf · to its count", codexion_1},
	{"4 2000 50 50 50 2 10 fifo · to its count", codexion_2},
	{"1 300 50 50 50 2 0 fifo · a burnout, alone", codexion_3},
	{"4 260 200 50 50 3 0 edf · a burnout among others", codexion_4},
};

static const t_test	g_philosophers[] = {
	{"4 2000 60 60 2 · to its count", philo_1},
	{"1 300 60 60 · a death, alone", philo_2},
	{"4 260 200 60 3 · a death among others", philo_3},
};

int	main(void) {
	char	title[64];

	fairy_setup();
	if (!getcwd(g_cwd, sizeof(g_cwd)))
		die("fairy: getcwd");
	g_tool = getenv("FAIRY_TOOL") ? getenv("FAIRY_TOOL") : "tsan";
	snprintf(title, sizeof(title), "%s", !strcmp(g_tool, "tsan") ? "ThreadSanitizer"
		: !strcmp(g_tool, "helgrind") ? "Helgrind" : !strcmp(g_tool, "drd") ? "DRD" : "AddressSanitizer");
	if (g_philo)
		run_group(title, g_philosophers, ARRAY_SIZE(g_philosophers));
	else
		run_group(title, g_codexion, ARRAY_SIZE(g_codexion));
	return fairy_summary();
}
