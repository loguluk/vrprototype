#include "../Source/vrPrototype/Public/EllicJoinRetry.h"
#include <cassert>

int main()
{
	FEllicJoinRetry Retry;
	assert(!Retry.TryBegin(0.0, true)); // No automatic joins before a button press.
	Retry.Request(10.0);
	assert(Retry.IsRequested());
	assert(!Retry.TryBegin(10.0, false)); // A client/travel world cannot start another join.
	assert(Retry.TryBegin(10.0, true));
	assert(!Retry.TryBegin(100.0, true)); // Even after a long wait only one attempt is in flight.
	Retry.Request(100.0); // Repeated button press cannot unlock/duplicate the current attempt.
	assert(!Retry.TryBegin(100.0, true));

	Retry.Failed(100.0);
	assert(Retry.IsRequested());
	assert(!Retry.TryBegin(101.999, true));
	Retry.Request(101.0); // Re-pressing during the delay cannot bypass it.
	assert(!Retry.TryBegin(101.0, true));
	assert(Retry.TryBegin(102.0, true)); // No second Y press is necessary.

	for (int i = 0; i < 1000; ++i) // No retry limit.
	{
		const double Now = 200.0 + i * 3.0;
		Retry.Failed(Now);
		assert(!Retry.TryBegin(Now + 1.0, true));
		assert(Retry.TryBegin(Now + 2.0, true));
	}

	Retry.Stop(); // A successful connection cancels every future retry.
	assert(!Retry.IsRequested());
	assert(!Retry.TryBegin(10000.0, true));
	Retry.Failed(10000.0); // A late failure must not re-arm a completed cycle.
	assert(!Retry.TryBegin(20000.0, true));
	Retry.Request(20000.0); // A new explicit press can start another cycle later.
	assert(Retry.TryBegin(20000.0, true));
	Retry.Stop();
	return 0;
}
