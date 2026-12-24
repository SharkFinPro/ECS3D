#ifndef LOGFILEARCHIVE_H
#define LOGFILEARCHIVE_H

#include <chrono>
#include <filesystem>
#include <string>

// Archives of one log file, kept beside it: "<stem>.<UTC start>.log" for a run and
// "<stem>.<UTC start>.part.log" for the lines a run had before it reached the size limit. A second run
// starting in the same second gets "-2" after the time. None of these functions logs or throws.

// ISO-8601 UTC with milliseconds, e.g. "2026-01-02T03:04:05.006Z": how every log line starts.
[[nodiscard]] std::string formatLogTimestamp(const std::chrono::system_clock::time_point& time);

// Renames a non-empty log to a free archive name, dated by its first line or else its last write time. A
// file that cannot be renamed is copied there and left for the caller to empty. Returns the archive's path,
// or an empty one when there is none.
std::filesystem::path archiveLogFile(const std::filesystem::path& file);

// The same for the part of a run that goes on. A non-empty previousPart is replaced, so a run keeps one.
std::filesystem::path archiveLogPart(const std::filesystem::path& file, const std::filesystem::path& previousPart);

// Deletes the archives of all but the newest keptRuns earlier runs. currentPart belongs to the run being
// written, so it is neither counted nor deleted. Only names of the forms above are touched.
void pruneLogArchives(const std::filesystem::path& file, int keptRuns, const std::filesystem::path& currentPart);

#endif  // LOGFILEARCHIVE_H
