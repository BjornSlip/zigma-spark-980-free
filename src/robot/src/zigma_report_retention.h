#ifndef ZIGMA_REPORT_RETENTION_H
#define ZIGMA_REPORT_RETENTION_H

/* Age uses receipt/creation epochs, never timezone-ambiguous vendor wall times.
 * Do not expire data while the system clock is still at its boot default. */
#define ZREPORT_YEAR_SECONDS (365.0 * 86400.0)
#define ZREPORT_STORE_BYTES (2u * 1024u * 1024u)
#define ZREPORT_LOCAL_BYTES (512u * 1024u)
#define ZREPORT_EVENT_LIMIT 8192u

static inline bool zr_expired(double received, time_t now) {
    return isfinite(received) && received >= 946684800.0 && (double)now >= 1577836800.0 &&
           received <= (double)now && (double)now - received >= ZREPORT_YEAR_SECONDS;
}
#endif
