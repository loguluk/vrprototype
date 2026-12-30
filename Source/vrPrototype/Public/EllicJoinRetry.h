#pragma once

/** Small engine-independent retry gate: one request, one in-flight attempt, no retry limit. */
class FEllicJoinRetry
{
public:
	static constexpr double RetryDelaySeconds = 2.0;

	void Request(double Now)
	{
		if (bRequested) return;
		bRequested = true;
		NextAttemptTime = Now;
	}

	bool TryBegin(double Now, bool bCanBegin)
	{
		if (!bCanBegin || !bRequested || bInFlight || Now < NextAttemptTime) return false;
		bInFlight = true;
		return true;
	}

	void Failed(double Now)
	{
		bInFlight = false;
		if (bRequested) NextAttemptTime = Now + RetryDelaySeconds;
	}

	void Stop()
	{
		bRequested = false;
		bInFlight = false;
		NextAttemptTime = 0.0;
	}

	bool IsRequested() const { return bRequested; }

private:
	bool bRequested = false;
	bool bInFlight = false;
	double NextAttemptTime = 0.0;
};
