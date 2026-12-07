// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "ProcessUtils.h"
#include "../logging/LoggerFactory.h"

#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace std;
using namespace Aws::Iot::DeviceClient::Logging;

namespace Aws
{
    namespace Iot
    {
        namespace DeviceClient
        {
            namespace Util
            {
                constexpr char ProcessUtils::TAG[];
                constexpr int ProcessUtils::COMMAND_FAILED;

                namespace
                {
                    constexpr int POLL_INTERVAL_MS = 100;
                    constexpr long FALLBACK_MAX_FD = 1024;
                    constexpr long MAX_FD_LIMIT = 65536;

                    /**
                     * Work out the descriptor limit before fork(): only async-signal-safe calls are allowed in the
                     * child of a multithreaded process.
                     */
                    long MaxFd()
                    {
                        long maxFd = sysconf(_SC_OPEN_MAX);
                        if (maxFd < 0 || maxFd > MAX_FD_LIMIT)
                        {
                            maxFd = FALLBACK_MAX_FD;
                        }
                        return maxFd;
                    }

                    vector<char *> ToArgv(const vector<string> &args)
                    {
                        vector<char *> argv;
                        argv.reserve(args.size() + 1);
                        for (const auto &arg : args)
                        {
                            argv.push_back(const_cast<char *>(arg.c_str()));
                        }
                        argv.push_back(nullptr);
                        return argv;
                    }

                    string Join(const vector<string> &args)
                    {
                        string joined;
                        for (const auto &arg : args)
                        {
                            if (!joined.empty())
                            {
                                joined += ' ';
                            }
                            joined += arg;
                        }
                        return joined;
                    }
                } // namespace

                void ProcessUtils::ExecChild(const vector<char *> &argv, long maxFd)
                {
                    int devNull = open("/dev/null", O_RDWR);
                    if (devNull >= 0)
                    {
                        dup2(devNull, STDIN_FILENO);
                        dup2(devNull, STDOUT_FILENO);
                        dup2(devNull, STDERR_FILENO);
                    }
                    for (long fd = STDERR_FILENO + 1; fd < maxFd; ++fd)
                    {
                        close(static_cast<int>(fd));
                    }
                    execvp(argv[0], argv.data());
                    _exit(127);
                }

                int ProcessUtils::RunCommand(const vector<string> &args, int timeoutMs)
                {
                    if (args.empty())
                    {
                        return COMMAND_FAILED;
                    }
                    const vector<char *> argv = ToArgv(args);
                    const long maxFd = MaxFd();

                    LOGM_DEBUG(TAG, "Running: %s", Join(args).c_str());
                    pid_t pid = fork();
                    if (pid < 0)
                    {
                        LOGM_ERROR(TAG, "fork failed for %s: errno=%d", args[0].c_str(), errno);
                        return COMMAND_FAILED;
                    }
                    if (pid == 0)
                    {
                        ExecChild(argv, maxFd);
                    }

                    const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(timeoutMs);
                    int status = 0;
                    pid_t waited = 0;
                    while ((waited = waitpid(pid, &status, WNOHANG)) == 0 && chrono::steady_clock::now() < deadline)
                    {
                        this_thread::sleep_for(chrono::milliseconds(POLL_INTERVAL_MS));
                    }
                    if (waited == 0)
                    {
                        LOGM_WARN(TAG, "%s did not finish within %d ms; killing it", args[0].c_str(), timeoutMs);
                        kill(pid, SIGKILL);
                        waitpid(pid, &status, 0);
                        return COMMAND_FAILED;
                    }
                    if (waited < 0 || !WIFEXITED(status))
                    {
                        LOGM_WARN(TAG, "%s did not exit normally", args[0].c_str());
                        return COMMAND_FAILED;
                    }
                    return WEXITSTATUS(status);
                }

                bool ProcessUtils::SpawnDetached(const vector<string> &args)
                {
                    if (args.empty())
                    {
                        return false;
                    }
                    const vector<char *> argv = ToArgv(args);
                    const long maxFd = MaxFd();

                    LOGM_DEBUG(TAG, "Starting in background: %s", Join(args).c_str());
                    pid_t pid = fork();
                    if (pid < 0)
                    {
                        LOGM_ERROR(TAG, "fork failed for %s: errno=%d", args[0].c_str(), errno);
                        return false;
                    }
                    if (pid == 0)
                    {
                        // Intermediate child: start a new session, fork the real command and exit at once so the
                        // command is reparented to init.
                        setsid();
                        pid_t grandchild = fork();
                        if (grandchild == 0)
                        {
                            ExecChild(argv, maxFd);
                        }
                        _exit(grandchild < 0 ? 1 : 0);
                    }

                    int status = 0;
                    if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
                    {
                        LOGM_ERROR(TAG, "Failed to start %s in the background", args[0].c_str());
                        return false;
                    }
                    return true;
                }

                bool ProcessUtils::IsTcpPortOpen(const string &address, uint16_t port)
                {
                    sockaddr_in addr{};
                    addr.sin_family = AF_INET;
                    addr.sin_port = htons(port);
                    if (inet_pton(AF_INET, address.c_str(), &addr.sin_addr) != 1)
                    {
                        return false;
                    }
                    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
                    if (fd < 0)
                    {
                        return false;
                    }
                    bool open = connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0;
                    close(fd);
                    return open;
                }

                bool ProcessUtils::WaitForTcpPort(const string &address, uint16_t port, int timeoutMs)
                {
                    const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(timeoutMs);
                    do
                    {
                        if (IsTcpPortOpen(address, port))
                        {
                            return true;
                        }
                        this_thread::sleep_for(chrono::milliseconds(POLL_INTERVAL_MS));
                    } while (chrono::steady_clock::now() < deadline);
                    return false;
                }
            } // namespace Util
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws
