#include "ServerConnector.h"
#include "PortFile.h"
#include <algorithm>
#include <exception>
#include <utility>

namespace net {

ServerConnector::ServerConnector(Target target, Hooks hooks)
  : m_target(std::move(target)),
    m_hooks(std::move(hooks)),
    m_state(m_target.portFile.empty() ? State::connecting : State::waitingForServer),
    m_port(m_target.port)
{
  m_thread = std::thread([this] { run(); });
}

ServerConnector::~ServerConnector()
{
  cancel();
  m_thread.join();
}

void ServerConnector::cancel()
{
  {
    const std::scoped_lock lock(m_mutex);
    if (isConnecting(m_state))
    {
      m_state = State::cancelled;
    }
  }

  m_wake.notify_all();
}

ServerConnector::State ServerConnector::state() const
{
  const std::scoped_lock lock(m_mutex);
  return m_state;
}

ServerConnector::Failure ServerConnector::failure() const
{
  const std::scoped_lock lock(m_mutex);
  return m_failure;
}

ConnectResult ServerConnector::result() const
{
  const std::scoped_lock lock(m_mutex);
  return m_result;
}

int ServerConnector::port() const
{
  const std::scoped_lock lock(m_mutex);
  return m_port;
}

bool ServerConnector::finished() const
{
  const std::scoped_lock lock(m_mutex);
  return m_finished;
}

std::chrono::seconds ServerConnector::elapsed() const
{
  return std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - m_start);
}

std::string ServerConnector::progressText() const
{
  const std::scoped_lock lock(m_mutex);
  if (m_state == State::waitingForServer)
  {
    return "Starting the local server...";
  }

  return "Connecting to " + m_target.host + ":" + std::to_string(m_port);
}

std::string ServerConnector::failureText(const std::filesystem::path& serverLog) const
{
  const std::scoped_lock lock(m_mutex);
  switch (m_failure)
  {
    case Failure::none:
      return {};
    case Failure::serverExited:
      return "The local server exited before it started listening. See " + serverLog.string() + ".";
    case Failure::noPortReported:
      return "The local server did not report a listening port in time. See " + serverLog.string() + ".";
    case Failure::couldNotConnect:
      break;
  }

  const std::string reason = m_error.empty() ? std::string(describe(m_result)) + "." + versionHint(m_result)
                                             : m_error + ".";
  return "Could not connect to " + m_target.host + ":" + std::to_string(m_port) + ": " + reason;
}

void ServerConnector::run()
{
  const auto deadline = m_start + m_target.timeout;

  try
  {
    if (awaitPort(deadline))
    {
      connectWithRetries(deadline);
    }
  }
  catch (const std::exception& e)
  {
    fail(Failure::couldNotConnect, e.what());
  }

  if (!m_target.portFile.empty())
  {
    removePortFile(m_target.portFile);
  }

  const std::scoped_lock lock(m_mutex);
  m_finished = true;
}

bool ServerConnector::awaitPort(const Clock::time_point deadline)
{
  if (m_target.portFile.empty())
  {
    return true;
  }

  const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
  const auto result = waitForPortFile(m_target.portFile, std::max(remaining, std::chrono::milliseconds(0)),
                                      m_hooks.childExited, std::chrono::milliseconds(50),
                                      [this](const std::chrono::milliseconds duration) { return pause(duration); });

  switch (result.status)
  {
    case PortFileWait::found:
    {
      const std::scoped_lock lock(m_mutex);
      if (m_state != State::waitingForServer)
      {
        return false;
      }

      m_port = result.port;
      m_state = State::connecting;
      return true;
    }
    case PortFileWait::childExited:
      fail(Failure::serverExited);
      return false;
    case PortFileWait::timedOut:
      fail(Failure::noPortReported);
      return false;
    case PortFileWait::stopped:
      return false;
  }

  return false;
}

void ServerConnector::connectWithRetries(const Clock::time_point deadline)
{
  do
  {
    if (isCancelled())
    {
      return;
    }

    if (m_hooks.childExited && m_hooks.childExited())
    {
      fail(Failure::serverExited);
      return;
    }

    if (!attemptOnce())
    {
      return;
    }
  }
  while (!pause(m_target.retryInterval) && Clock::now() < deadline);

  fail(Failure::couldNotConnect);
}

bool ServerConnector::attemptOnce()
{
  const ConnectResult result = m_hooks.attempt(port());

  {
    const std::scoped_lock lock(m_mutex);
    m_result = result;
  }

  if (result == ConnectResult::accepted)
  {
    succeed();
    return false;
  }

  if (endsConnectRetries(result))
  {
    fail(Failure::couldNotConnect);
    return false;
  }

  return true;
}

void ServerConnector::succeed()
{
  {
    const std::scoped_lock lock(m_mutex);
    if (m_state != State::cancelled)
    {
      m_state = State::connected;
      return;
    }
  }

  if (m_hooks.close)
  {
    m_hooks.close();
  }
}

void ServerConnector::fail(const Failure failure, const std::string& error)
{
  const std::scoped_lock lock(m_mutex);
  if (m_state == State::cancelled)
  {
    return;
  }

  m_state = State::failed;
  m_failure = failure;
  m_error = error;
}

bool ServerConnector::pause(const std::chrono::milliseconds duration)
{
  std::unique_lock lock(m_mutex);
  return m_wake.wait_for(lock, duration, [this] { return m_state == State::cancelled; });
}

bool ServerConnector::isCancelled() const
{
  return state() == State::cancelled;
}

}
