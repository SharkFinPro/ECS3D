#ifndef PARENTCHANNEL_H
#define PARENTCHANNEL_H

#include <cstddef>
#include <functional>
#include <string>

// The --control-stdin channel: the process that spawned this server holds the write end of the pipe on stdin,
// writes the edit token as one line, and closes it (or dies) to ask for an orderly shutdown.

inline constexpr std::size_t maxParentTokenLine = 4096;

// Blocks for input and returns how much it stored in buffer; 0 once the input has ended.
using ParentInput = std::function<std::size_t(char* buffer, std::size_t capacity)>;

enum class TokenLineStatus
{
  ended,     // the input ended before a newline: the parent is already gone
  complete,
  tooLong
};

struct TokenLine
{
  TokenLineStatus status = TokenLineStatus::ended;
  std::string token;
};

[[nodiscard]] TokenLine readTokenLine(const ParentInput& input);

// Takes over the pipe on stdin, leaving the null device there so nothing else in the process, or in a child it
// starts, touches the pipe: on Windows even querying a pipe that has a blocked read waits for that read.
[[nodiscard]] ParentInput takeParentInput();

// Requests shutdown from a detached thread once the input ends.
void shutDownWhenInputEnds(ParentInput input);

#endif //PARENTCHANNEL_H
