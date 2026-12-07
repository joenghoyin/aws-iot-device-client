// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "../../source/util/ProcessUtils.h"
#include "gtest/gtest.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace std;
using namespace Aws::Iot::DeviceClient::Util;

TEST(ProcessUtils, RunCommandReturnsExitCode)
{
    ASSERT_EQ(0, ProcessUtils::RunCommand({"/bin/sh", "-c", "exit 0"}, 5000));
    ASSERT_EQ(3, ProcessUtils::RunCommand({"/bin/sh", "-c", "exit 3"}, 5000));
}

TEST(ProcessUtils, RunCommandMissingProgram)
{
    ASSERT_EQ(127, ProcessUtils::RunCommand({"/nonexistent/program"}, 5000));
}

TEST(ProcessUtils, RunCommandTimesOut)
{
    ASSERT_EQ(ProcessUtils::COMMAND_FAILED, ProcessUtils::RunCommand({"/bin/sh", "-c", "sleep 10"}, 200));
}

TEST(ProcessUtils, RunCommandEmpty)
{
    ASSERT_EQ(ProcessUtils::COMMAND_FAILED, ProcessUtils::RunCommand({}, 1000));
}

TEST(ProcessUtils, SpawnDetachedRunsCommand)
{
    const string marker = "/tmp/aws-iot-device-client-test-spawn-" + to_string(getpid());
    unlink(marker.c_str());
    ASSERT_TRUE(ProcessUtils::SpawnDetached({"/bin/sh", "-c", "touch " + marker}));
    bool created = false;
    for (int i = 0; i < 50 && !created; ++i)
    {
        created = access(marker.c_str(), F_OK) == 0;
        usleep(100 * 1000);
    }
    unlink(marker.c_str());
    ASSERT_TRUE(created);
}

TEST(ProcessUtils, TcpPortProbe)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(fd, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ASSERT_EQ(0, ::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)));
    socklen_t len = sizeof(addr);
    ASSERT_EQ(0, getsockname(fd, reinterpret_cast<sockaddr *>(&addr), &len));
    const uint16_t port = ntohs(addr.sin_port);

    // Bound but not listening: refused
    ASSERT_FALSE(ProcessUtils::IsTcpPortOpen("127.0.0.1", port));
    ASSERT_EQ(0, listen(fd, 1));
    ASSERT_TRUE(ProcessUtils::IsTcpPortOpen("127.0.0.1", port));
    ASSERT_TRUE(ProcessUtils::WaitForTcpPort("127.0.0.1", port, 1000));
    close(fd);

    ASSERT_FALSE(ProcessUtils::WaitForTcpPort("127.0.0.1", port, 200));
    ASSERT_FALSE(ProcessUtils::IsTcpPortOpen("not-an-address", port));
}
