#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

/*
 * How late this machine wakes a thread that sleeps 1 ms, with [threads] (16
 * by default) doing the same for 0.4 s, as a simulation does: run.sh turns
 * the 99th percentile into the tolerance the timing checks add to the
 * subject's 10 ms, once for 16 threads and once for 200, the evaluation's
 * limit. Prints "<p99 ms> <max ms>".
 */

#define MAX_THREADS	256
#define ROUNDS	400

static long	g_late[MAX_THREADS][ROUNDS];

static long	now_us(void) {
	struct timespec	ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000L + ts.tv_nsec / 1000;
}

static void	*sleeper(void *arg) {
	long	*late = arg;

	for (int i = 0; i < ROUNDS; i++) {
		long	t = now_us();

		usleep(1000);
		late[i] = now_us() - t - 1000;
	}
	return NULL;
}

static int	cmp(const void *a, const void *b) {
	return (*(const long *)a > *(const long *)b) - (*(const long *)a < *(const long *)b);
}

int	main(int argc, char **argv) {
	int			threads = argc > 1 ? atoi(argv[1]) : 16;
	pthread_t	t[MAX_THREADS];
	long		*all = &g_late[0][0];
	int			n;

	if (threads < 1 || threads > MAX_THREADS)
		threads = 16;
	n = threads * ROUNDS;
	for (int i = 0; i < threads; i++)
		pthread_create(&t[i], NULL, sleeper, g_late[i]);
	for (int i = 0; i < threads; i++)
		pthread_join(t[i], NULL);
	qsort(all, n, sizeof(long), cmp);
	printf("%.1f %.1f\n", all[n * 99 / 100] / 1000.0, all[n - 1] / 1000.0);
	return 0;
}
