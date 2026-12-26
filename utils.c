#include "codexion_fairy.h"

/*
 * The program runs as the evaluator runs it: built by its Makefile, given
 * arguments, in a process group of its own, stopped at a deadline. What its
 * log shows is log.c's; then the shared C core.
 */

const t_words	*g_words;
int				g_philo;
double			g_slack = 2;
double			g_slack_heavy = 2;
const t_test	*g_current;
int				*g_hung;
int				*g_loose;
int				*g_beaten;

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
	g_hung = mmap(NULL, 3 * sizeof(int), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (g_hung == MAP_FAILED)
		die("fairy: mmap");
	g_loose = g_hung + 1;
	g_beaten = g_hung + 2;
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

void	append(char **buf, size_t *len, size_t *cap, const char *data, size_t n) {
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

/* Does a living process have it open? The run is over: it is another program's,
 * which happened to start meanwhile. By its inode: sem_open creates it under
 * a temporary name, the one that /proc shows. */
static int	in_use(const char *sem_path) {
	DIR				*d = opendir("/proc");
	struct dirent	*e;
	struct stat		st;
	char			path[300], line[4400];
	unsigned long	inode;
	int				found = 0;
	FILE			*f;

	if (stat(sem_path, &st) < 0)
		st.st_ino = 0;
	while (d && !found && (e = readdir(d))) {
		snprintf(path, sizeof(path), "/proc/%s/maps", e->d_name);
		if (!isdigit((unsigned char)*e->d_name) || !(f = fopen(path, "r")))
			continue ;
		while (!found && fgets(line, sizeof(line), f))
			found = strstr(line, "/dev/shm/sem.") && sscanf(line, "%*s %*s %*s %*s %lu", &inode) == 1 && inode == st.st_ino;
		fclose(f);
	}
	if (d)
		closedir(d);
	return found;
}

/* The semaphores a run created and did not unlink: unlinked, so that the next
 * run starts clean, and named in a warning, unless the tester killed the
 * program (killed) before it could. */
static void	check_semaphores(const char *before, int killed) {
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
		snprintf(path, sizeof(path), "/dev/shm/%s", s);
		if (in_use(path))
			continue ;
		if (count++ < 3)
			n += snprintf(left + n, sizeof(left) - n, "%s%s", n ? ", " : "", s + 4);
		unlink(path);
	}
	if (count > 3)
		snprintf(left + n, sizeof(left) - n, " and %d more", count - 3);
	if (count && !killed)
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
 * or more with a margin of 10 ms: one late wake-up may be the machine's. If
 * someone does each time, check_log tells whose fault it is. */
static void	run_again(const t_test *t, long deadline, t_run *run) {
	long	at = burnt_at(run), first = at;
	int		runs = 1;

	if (!t->tight || t->expect != LIVES || atoi(t->args) < 50)
		return ;
	for (; at >= 0; runs++) {
		note_overrun(t->args, run);
		if (runs == 3)
			return ;
		free_run(run);
		run_shown(t->args, t->expect, deadline, run);
		at = burnt_at(run);
	}
	if (first >= 0)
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
		check_semaphores(before, run.timed_out);
	check_ending(t->args, t->expect, &run);
	if (t->expect != REJECTS && t->expect != ENDS)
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
	static const char	*tags[] = {GREEN "[OK]", RED "[KO]", YELLOW "[WARN]"};
	static char			log[16384];
	int					titled = 0;	/* 1 in the -v view, 2 in both */
	int					res;

	for (size_t i = 0; i < n; i++) {
		res = fork_test(&tests[i], log, sizeof(log));
		if (res == 1 && g_lenient)
			res = 2;
		g_count[res]++;
		if (!titled || (titled == 1 && res)) {
			g_tag = !res ? VERBOSE_ONLY : titled ? DEFAULT_ONLY : "";
			section(title);
			titled = res ? 2 : 1;
		}
		g_tag = res ? "" : VERBOSE_ONLY;
		printf("%s%s" RESET " %s\n", g_tag, tags[res], tests[i].name);
		print_log(title, tests[i].name, log);
		if (res == 1 && getenv("FAIRY_FAIL_FAST"))
			exit(fairy_summary());	/* -x: the first failure ends the run */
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
