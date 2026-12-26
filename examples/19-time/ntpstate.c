// ntpstate: read the NTP state of the kernel clock with adjtimex() in
// read-only mode (modes = 0 needs no privileges), then measure how fast
// CLOCK_MONOTONIC runs relative to CLOCK_MONOTONIC_RAW.
//
//   ntpstate [SECONDS]
#include <stdio.h>
#include <stdlib.h>
#include <sys/timex.h>
#include <time.h>
#include <unistd.h>

static double now(clockid_t id)
{
	struct timespec ts;

	clock_gettime(id, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
	double secs = argc > 1 ? atof(argv[1]) : 2.0;
	struct timex tx = { .modes = 0 };	// read only
	int state = adjtimex(&tx);

	if (state < 0) {
		perror("adjtimex");
		return 1;
	}
	// ANCHOR: print
	// freq is in ppm with a 16-bit fractional part.
	printf("clock state   : %s\n", state == TIME_ERROR ? "TIME_ERROR (unsynchronized)"
						       : "TIME_OK (synchronized)");
	printf("freq          : %+.3f ppm\n", tx.freq / 65536.0);
	printf("offset        : %ld %s\n", tx.offset, tx.status & STA_NANO ? "ns" : "us");
	printf("maxerror      : %ld us\n", tx.maxerror);
	printf("tick          : %ld us\n", tx.tick);
	printf("tai offset    : %d s\n", tx.tai);
	printf("STA_PLL %d  STA_UNSYNC %d  STA_NANO %d\n", !!(tx.status & STA_PLL),
	       !!(tx.status & STA_UNSYNC), !!(tx.status & STA_NANO));
	// ANCHOR_END: print

	// ANCHOR: drift
	double m0 = now(CLOCK_MONOTONIC), r0 = now(CLOCK_MONOTONIC_RAW);
	usleep(secs * 1e6);
	double m1 = now(CLOCK_MONOTONIC), r1 = now(CLOCK_MONOTONIC_RAW);
	double ppm = ((m1 - m0) - (r1 - r0)) / (r1 - r0) * 1e6;
	// ANCHOR_END: drift

	printf("MONOTONIC - RAW since boot : %+.6f s\n", m1 - r1);
	printf("MONOTONIC vs RAW rate      : %+.3f ppm over %.1f s\n", ppm, secs);
	return 0;
}
