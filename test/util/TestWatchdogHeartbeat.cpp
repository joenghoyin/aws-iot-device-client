// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "../../source/util/WatchdogHeartbeat.h"
#include "gtest/gtest.h"

#include <fstream>
#include <unistd.h>

using namespace std;
using namespace Aws::Iot::DeviceClient::Util;

namespace
{
    long ReadValue(const string &path)
    {
        ifstream in(path);
        long value = -1;
        in >> value;
        return value;
    }
} // namespace

TEST(WatchdogHeartbeat, WritesUptimeOnStart)
{
    const string path = "/tmp/aws-iot-device-client-test-watchdog-" + to_string(getpid());
    unlink(path.c_str());
    {
        WatchdogHeartbeat heartbeat(path, chrono::hours(1));
        long value = ReadValue(path);
        long now = WatchdogHeartbeat::UptimeSeconds();
        ASSERT_GE(value, 0);
        ASSERT_LE(value, now);
        ASSERT_GE(value, now - 2);
    }
    // The file stays after the heartbeat stops; no temporary file is left behind
    ASSERT_EQ(0, access(path.c_str(), F_OK));
    ASSERT_NE(0, access((path + ".tmp").c_str(), F_OK));
    unlink(path.c_str());
}

TEST(WatchdogHeartbeat, RewritesPeriodically)
{
    const string path = "/tmp/aws-iot-device-client-test-watchdog-periodic-" + to_string(getpid());
    {
        WatchdogHeartbeat heartbeat(path, chrono::milliseconds(50));
        // Replace the value; the next beat must overwrite it
        {
            ofstream out(path, ios::trunc);
            out << -5 << '\n';
        }
        usleep(300 * 1000);
        ASSERT_GE(ReadValue(path), 0);
    }
    unlink(path.c_str());
}

TEST(WatchdogHeartbeat, UnwritableLocation)
{
    WatchdogHeartbeat heartbeat("/nonexistent-dir/watchdog", chrono::hours(1));
    ASSERT_FALSE(heartbeat.Beat());
}
