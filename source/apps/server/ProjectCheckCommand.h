#ifndef PROJECTCHECKCOMMAND_H
#define PROJECTCHECKCOMMAND_H

#include <iosfwd>
#include <string>

inline constexpr int projectCheckClean = 0;
inline constexpr int projectCheckFoundProblems = 1;
inline constexpr int projectCheckUnreadable = 2;

// --check-project: prints a line per problem and returns the exit code. Warnings alone exit as clean.
[[nodiscard]] int runProjectCheck(const std::string& argument, std::ostream& out);

#endif //PROJECTCHECKCOMMAND_H
