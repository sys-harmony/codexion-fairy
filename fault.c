#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Linked into a copy of the project with -Wl,--wrap=malloc,--wrap=pthread_create,
 * --wrap=fork: the project's own calls go through here, not the C library's.
 *   FAIRY_FAIL=malloc:3   the 3rd malloc returns NULL (pthread_create: EAGAIN,
 *                         fork: -1)
 *   FAIRY_WHERE=<file>    where that call was made, and where the program was
 *                         loaded: two addresses, for addr2line
 *   FAIRY_COUNT=<file>    how many of each the run made, written at exit by
 *                         the process that started it: "malloc thread fork"
 */

void	*__real_malloc(size_t size);
int		__real_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg);
pid_t	__real_fork(void);

extern const char	__executable_start[];	/* from the linker */

static long	g_calls[3];
static long	g_fail_at;
static int	g_fail_kind = -1;
static pid_t	g_main;

__attribute__((constructor))
static void	fault_setup(void) {
	const char	*s = getenv("FAIRY_FAIL");
	const char	*kinds[] = {"malloc:", "thread:", "fork:"};

	g_main = getpid();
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

int	__wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) {
	return fails(1, __builtin_return_address(0)) ? 11 /* EAGAIN */ : __real_pthread_create(t, a, fn, arg);
}

pid_t	__wrap_fork(void) {
	return fails(2, __builtin_return_address(0)) ? -1 : __real_fork();
}
