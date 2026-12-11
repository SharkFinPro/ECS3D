#ifndef CRASHREPORTING_H
#define CRASHREPORTING_H

#include <string_view>

// Starts Sentry crash reporting for this process when the build has it (ECS3D_SENTRY) and the environment variable
// ECS3D_SENTRY_DSN is set. Otherwise does nothing. Call once, early in main(); appName tags the process (server,
// client, editor). Never throws.
void initCrashReporting(std::string_view appName);

// Flushes pending events and stops reporting. Safe to call when reporting never started.
void shutdownCrashReporting();

#endif  // CRASHREPORTING_H
