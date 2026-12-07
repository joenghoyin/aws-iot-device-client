// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#ifndef AWS_IOT_DEVICE_CLIENT_PROCESSUTILS_H
#define AWS_IOT_DEVICE_CLIENT_PROCESSUTILS_H

#include <cstdint>
#include <string>
#include <vector>

namespace Aws
{
    namespace Iot
    {
        namespace DeviceClient
        {
            namespace Util
            {
                /**
                 * \brief Helpers for running helper programs and probing local TCP servers.
                 *
                 * Child processes get /dev/null as stdin, stdout and stderr and inherit no other file descriptors,
                 * so a daemon they start never holds the Device Client's sockets or blocks on its output.
                 */
                class ProcessUtils
                {
                  public:
                    /**
                     * \brief Exit code returned by RunCommand when the command could not be run or timed out
                     */
                    static constexpr int COMMAND_FAILED = -1;

                    /**
                     * \brief Run a command and wait for it to finish.
                     *
                     * The command is looked up on PATH. If it is still running after timeoutMs it is killed.
                     *
                     * @param argv the program followed by its arguments
                     * @param timeoutMs how long to wait for the command to exit
                     * @return the command's exit code, or COMMAND_FAILED if it could not be started, was killed by a
                     * signal or timed out
                     */
                    static int RunCommand(const std::vector<std::string> &argv, int timeoutMs);

                    /**
                     * \brief Start a long-running command in the background and return without waiting for it.
                     *
                     * The command is detached (double fork) so it is reparented to init and never becomes a zombie of
                     * the Device Client.
                     *
                     * @param argv the program followed by its arguments
                     * @return true if the command was started
                     */
                    static bool SpawnDetached(const std::vector<std::string> &argv);

                    /**
                     * \brief Check whether a TCP server accepts connections at the given IPv4 address and port
                     *
                     * @param address IPv4 address in dotted-decimal form
                     * @param port TCP port
                     * @return true if a connection succeeded
                     */
                    static bool IsTcpPortOpen(const std::string &address, uint16_t port);

                    /**
                     * \brief Wait until a TCP server accepts connections at the given address and port
                     *
                     * @param address IPv4 address in dotted-decimal form
                     * @param port TCP port
                     * @param timeoutMs how long to keep trying
                     * @return true if the port opened before the timeout
                     */
                    static bool WaitForTcpPort(const std::string &address, uint16_t port, int timeoutMs);

                  private:
                    static constexpr char TAG[] = "ProcessUtils.cpp";

                    /**
                     * \brief In a freshly forked child: point stdio at /dev/null, close every other descriptor and
                     * exec argv. Never returns.
                     */
                    static void ExecChild(const std::vector<char *> &argv, long maxFd);
                };
            } // namespace Util
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws

#endif // AWS_IOT_DEVICE_CLIENT_PROCESSUTILS_H
