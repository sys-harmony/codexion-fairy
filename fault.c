#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Linked into a copy of the project with -Wl,--wrap=malloc, and so on for
 * pthread_create, fork, pthread_mutex_unlock and sem_post: the project's own
 * calls go through here, not the C library's.
 *   FAIRY_FAIL=malloc:3   the 3rd malloc returns NULL (pthread_create: EAGAIN,
 *                         fork: -1)
 *   FAIRY_WHERE=<file>    where that call was made, and where the program was
 *                         loaded: two addresses, for addr2line
 *   FAIRY_COUNT=<file>    how many of each the run made, written at exit by
 *                         the process that started it: "malloc thread fork"
 *   FAIRY_SLOW=2          the 2nd thread created (0: the main one), in each
 *                         process, loses the CPU for 5 to 15 ms each time it
 *                         gives a lock back, as the scheduler may decide
 */

void	*__real_malloc(size_t size);
int		__real_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg);
pid_t	__real_fork(void);
int		__real_pthread_mutex_unlock(pthread_mutex_t *m);
int		__real_sem_post(sem_t *s);

extern const char	__executable_start[];	/* from the linker */

static long	g_calls[3];
static long	g_fail_at;
static int	g_fail_kind = -1;
static pid_t	g_main;
static int		g_slow = -1;		/* the thread slowed down */
static int		g_created;			/* threads so far, in this process */
static __thread int	g_thread;	/* which one this is */

__attribute__((constructor))
static void	fault_setup(void) {
	const char	*s = getenv("FAIRY_FAIL");
	const char	*kinds[] = {"malloc:", "thread:", "fork:"};

	g_main = getpid();
	if (getenv("FAIRY_SLOW"))
		g_slow = atoi(getenv("FAIRY_SLOW"));
	for (int i = 0; s && i < 3; i++)
		if (!strncmp(s, kinds[i], strlen(kinds[i]))) {
			g_fail_kind = i;
			g_fail_at = atol(s + strlen(kinds[i]));
		}
}

__attribute__((destructor))
static void	fault_count(void) {
	const char	*path = getenv("FAIRY_COUNT");
	FILE		*f;

	if (!path || getpid() != g_main || !(f = fopen(path, "w")))
		return ;
	fprintf(f, "%ld %ld %ld\n", g_calls[0], g_calls[1], g_calls[2]);
	fclose(f);
}

/* The n-th call of this kind, counted across threads: is it the one to fail? */
static int	fails(int kind, char *caller) {
	long		n = __atomic_add_fetch(&g_calls[kind], 1, __ATOMIC_SEQ_CST);
	const char	*path;
	int			fd;

	if (kind != g_fail_kind || n != g_fail_at)
		return 0;
	if ((path = getenv("FAIRY_WHERE")) && (fd = open(path, O_WRONLY | O_TRUNC)) >= 0) {
		dprintf(fd, "%lx %lx\n", (unsigned long)caller - 1, (unsigned long)__executable_start);
		close(fd);
	}
	return 1;
}

void	*__wrap_malloc(size_t size) {
	return fails(0, __builtin_return_address(0)) ? NULL : __real_malloc(size);
}

/* A thread that knows its number, to tell whether it is the slow one */
typedef struct s_start {
	void	*(*fn)(void *);
	void	*arg;
	int		thread;
}	t_start;

static void	*numbered(void *p) {
	t_start	start = *(t_start *)p;

	free(p);
	g_thread = start.thread;
	return start.fn(start.arg);
}

int	__wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) {
	t_start	*start;

	if (fails(1, __builtin_return_address(0)))
		return 11; /* EAGAIN */
	if (g_slow < 0 || !(start = __real_malloc(sizeof(*start))))
		return __real_pthread_create(t, a, fn, arg);
	*start = (t_start){fn, arg, __atomic_add_fetch(&g_created, 1, __ATOMIC_SEQ_CST)};
	return __real_pthread_create(t, a, numbered, start);
}

pid_t	__wrap_fork(void) {
	pid_t	pid = fails(2, __builtin_return_address(0)) ? -1 : __real_fork();

	if (!pid)
		g_created = g_thread = 0;
	return pid;
}

static void	lose_the_cpu(void) {
	static __thread unsigned int	seed;

	if (g_thread != g_slow)
		return ;
	if (!seed)
		seed = getpid();
	usleep(5000 + rand_r(&seed) % 10000);
}

int	__wrap_pthread_mutex_unlock(pthread_mutex_t *m) {
	int	res = __real_pthread_mutex_unlock(m);

	lose_the_cpu();
	return res;
}

int	__wrap_sem_post(sem_t *s) {
	int	res = __real_sem_post(s);

	lose_the_cpu();
	return res;
}
