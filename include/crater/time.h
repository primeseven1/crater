#pragma once

#include <crater/common.h>
#include <crater/types.h>

#include <arch/posix.h>

static inline bool timespec_valid(struct timespec ts) {
	return (ts.tv_nsec >= 0 && ts.tv_nsec < 1000000000ll);
}

static inline i64 timespec_ns(struct timespec ts) {
	return (ts.tv_sec * 1000000000ll) + ts.tv_nsec;
}

static inline i64 timespec_us(struct timespec ts) {
	return (ts.tv_sec * 1000000ll) + (ts.tv_nsec / 1000ll);
}

static inline i64 timespec_ms(struct timespec ts) {
	return (ts.tv_sec * 1000ll) + (ts.tv_nsec / 1000000ll);
}

/* Convert a timespec to another unit of time, sec is the amount of units per second, and ns is the number of nanoseconds per unit */
static inline bool ckd_timespec_convert(struct timespec ts, u64 sec, u64 ns, i64* out) {
	i64 frac = ts.tv_nsec / ns;
	if (ts.tv_sec < 0) {
		ts.tv_sec++;
		frac -= sec;
	}
	const bool ret = ckd_mul(out, ts.tv_sec, sec);
	return (ret | ckd_add(out, *out, frac));
}

static inline bool ckd_timespec_ns(struct timespec ts, i64* out) {
	return ckd_timespec_convert(ts, 1000000000ll, 1ll, out);
}

static inline bool ckd_timespec_us(struct timespec ts, i64* out) {
	return ckd_timespec_convert(ts, 1000000ll, 1000ll, out);
}

static inline bool ckd_timespec_ms(struct timespec ts, i64* out) {
	return ckd_timespec_convert(ts, 1000ll, 1000000ll, out);
}

static inline struct timespec timespec_from_ns(i64 ns) {
	struct timespec ret = { .tv_sec = ns / 1000000000ll, .tv_nsec = ns % 1000000000ll };
	if (ret.tv_nsec < 0) {
		ret.tv_sec--;
		ret.tv_nsec += 1000000000ll;
	}
	return ret;
}

static inline struct timespec timespec_from_us(i64 us) {
	struct timespec ret = { .tv_sec = us / 1000000ll, .tv_nsec = (us % 1000000ll) * 1000ll };
	if (ret.tv_nsec < 0) {
		ret.tv_sec--;
		ret.tv_nsec += 1000000000ll;
	}
	return ret;
}

static inline struct timespec timespec_from_ms(i64 ms) {
	struct timespec ret = { .tv_sec = ms / 1000ll, .tv_nsec = (ms % 1000ll) * 1000000ll };
	if (ret.tv_nsec < 0) {
		ret.tv_sec--;
		ret.tv_nsec += 1000000000ll;
	}
	return ret;
}

static inline struct timespec timespec_add(struct timespec a, struct timespec b) {
	struct timespec ts = { .tv_sec = a.tv_sec + b.tv_sec, .tv_nsec = a.tv_nsec + b.tv_nsec };
	if (ts.tv_nsec >= 1000000000ll) {
		ts.tv_sec++;
		ts.tv_nsec -= 1000000000ll;
	}
	return ts;
}

static inline struct timespec timespec_sub(struct timespec a, struct timespec b) {
	struct timespec ts = { .tv_sec = a.tv_sec - b.tv_sec, .tv_nsec = a.tv_nsec - b.tv_nsec };
	if (ts.tv_nsec < 0) {
		ts.tv_sec--;
		ts.tv_nsec += 1000000000ll;
	}
	return ts;
}

static inline bool ckd_timespec_add(struct timespec a, struct timespec b, struct timespec* out) {
	bool ret = ckd_add(&out->tv_sec, a.tv_sec, b.tv_sec);
	out->tv_nsec = a.tv_nsec + b.tv_nsec;
	if (out->tv_nsec >= 1000000000ll) {
		ret ^= ckd_add(&out->tv_sec, out->tv_sec, 1ll);
		out->tv_nsec -= 1000000000ll;
	}
	return ret;
}

static inline bool ckd_timespec_sub(struct timespec a, struct timespec b, struct timespec* out) {
	bool ret = ckd_sub(&out->tv_sec, a.tv_sec, b.tv_sec);
	out->tv_nsec = a.tv_nsec - b.tv_nsec;
	if (out->tv_nsec < 0) {
		ret ^= ckd_sub(&out->tv_sec, out->tv_sec, 1ll);
		out->tv_nsec += 1000000000ll;
	}
	return ret;
}

static inline int timespec_cmp(struct timespec a, struct timespec b) {
	if (a.tv_sec != b.tv_sec)
		return (a.tv_sec > b.tv_sec) ? 1 : -1;
	if (a.tv_nsec != b.tv_nsec)
		return (a.tv_nsec > b.tv_nsec) ? 1 : -1;
	return 0;
}
