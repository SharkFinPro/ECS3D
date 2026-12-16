#include "CrashReporting.h"
#include <cstdlib>
#include <string>

#ifdef ECS3D_SENTRY
#include <sentry.h>
#endif

#ifdef ECS3D_SENTRY
void initCrashReporting(const std::string_view appName)
{
  const char* dsn = std::getenv("ECS3D_SENTRY_DSN");
  if (dsn == nullptr || *dsn == '\0')
  {
    return;
  }

  sentry_options_t* options = sentry_options_new();
  sentry_options_set_dsn(options, dsn);
  sentry_options_set_environment(options, std::getenv("ECS3D_SENTRY_ENVIRONMENT") != nullptr
                                            ? std::getenv("ECS3D_SENTRY_ENVIRONMENT") : "development");
  sentry_options_set_traces_sample_rate(options, 0.0);
  sentry_options_set_database_path(options, ".sentry-native");

  if (sentry_init(options) != 0)
  {
    return;
  }

  sentry_set_tag("app", std::string(appName).c_str());
}

void shutdownCrashReporting()
{
  sentry_close();
}
#else
void initCrashReporting(std::string_view) {}

void shutdownCrashReporting() {}
#endif
