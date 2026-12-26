#include "codexion_fairy.h"

/*
 * Invalid arguments: Codexion must refuse them, without running the
 * simulation, nor crashing, nor hanging. Philosophers says nothing of them:
 * there, what goes wrong only warns. A count of zero may be refused, or over
 * at once: both make sense. The wrapping numbers come from
 * 42PhilosophersHelper.
 */

static const t_test	g_codexion[] = {
	{"no argument", .args = "", .expect = REJECTS},
	{"7 arguments", .args = "4 800 200 200 200 5 0", .expect = REJECTS},
	{"9 arguments", .args = "4 800 200 200 200 5 0 edf 1", .expect = REJECTS},
	{"negative coders", .args = "-4 800 200 200 200 5 0 edf", .expect = REJECTS},
	{"negative time_to_burnout", .args = "4 -800 200 200 200 5 0 edf", .expect = REJECTS},
	{"negative time_to_refactor", .args = "4 800 200 200 -200 5 0 edf", .expect = REJECTS},
	{"negative compiles", .args = "4 800 200 200 200 -5 0 edf", .expect = REJECTS},
	{"negative cooldown", .args = "4 800 200 200 200 5 -1 edf", .expect = REJECTS},
	{"letters", .args = "4 abc 200 200 200 5 0 edf", .expect = REJECTS},
	{"digits then letters", .args = "4 800 2x0 200 200 5 0 edf", .expect = REJECTS},
	{"a decimal", .args = "4 800 200.5 200 200 5 0 edf", .expect = REJECTS},
	{"past INT_MAX", .args = "4 99999999999 200 200 200 5 0 edf", .expect = REJECTS},
	{"UINT_MAX coders", .args = "4294967295 800 200 200 200 5 0 edf", .expect = REJECTS},
	{"2^64 + 10 coders: 10 once wrapped", .args = "18446744073709551626 800 200 200 200 5 0 edf", .expect = REJECTS},
	{"letters after the coders", .args = "4a 800 200 200 200 5 0 edf", .expect = REJECTS},
	{"letters after the compiles", .args = "4 800 200 200 200 5x 0 edf", .expect = REJECTS},
	{"an empty argument", .args = "4 '' 200 200 200 5 0 edf", .expect = REJECTS},
	{"zero coders", .args = "0 800 200 200 200 5 0 edf", .expect = REJECTS},
	{"zero compiles: refused, or over at once", .args = "4 800 200 200 200 0 0 edf", .expect = ENDS},
	{"scheduler EDF, in capitals", .args = "4 800 200 200 200 5 0 EDF", .expect = REJECTS},
	{"scheduler rr", .args = "4 800 200 200 200 5 0 rr", .expect = REJECTS},
	{"scheduler empty", .args = "4 800 200 200 200 5 0 ''", .expect = REJECTS},
};

static const t_test	g_philosophers[] = {
	{"no argument", .args = "", .expect = REJECTS},
	{"3 arguments", .args = "5 800 200", .expect = REJECTS},
	{"6 arguments", .args = "5 800 200 200 7 1", .expect = REJECTS},
	{"negative philosophers", .args = "-5 800 200 200", .expect = REJECTS},
	{"negative time_to_die", .args = "5 -800 200 200", .expect = REJECTS},
	{"negative meals", .args = "5 800 200 200 -7", .expect = REJECTS},
	{"letters", .args = "5 abc 200 200", .expect = REJECTS},
	{"digits then letters", .args = "5 800 2x0 200", .expect = REJECTS},
	{"past INT_MAX", .args = "5 99999999999 200 200", .expect = REJECTS},
	{"UINT_MAX philosophers", .args = "4294967295 800 200 200", .expect = REJECTS},
	{"2^64 + 10 philosophers: 10 once wrapped", .args = "18446744073709551626 800 200 200 5", .expect = REJECTS},
	{"letters after the philosophers", .args = "4a 600 200 200", .expect = REJECTS},
	{"letters after the meals", .args = "5 800 200 200 5fs", .expect = REJECTS},
	{"an empty argument", .args = "5 '' 200 200", .expect = REJECTS},
	{"zero philosophers", .args = "0 800 200 200", .expect = REJECTS},
	{"zero meals: refused, or over at once", .args = "5 800 200 200 0", .expect = ENDS},
};

int	main(void) {
	fairy_setup();
	if (g_philo) {
		g_lenient = 1;
		RUN_GROUP("invalid arguments · outside the subject", g_philosophers);
	} else
		RUN_GROUP("invalid arguments", g_codexion);
	return fairy_summary();
}
