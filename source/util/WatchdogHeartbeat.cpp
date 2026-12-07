// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "WatchdogHeartbeat.h"
#include "../logging/LoggerFactory.h"

#include <cstdio>
#include <ctime>
#include <fstream>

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
                constexpr char WatchdogHeartbeat::DEFAULT_STATUS_FILE[];
                constexpr int WatchdogHeartbeat::DEFAULT_INTERVAL_SECONDS;
                constexpr char WatchdogHeartbeat::TAG[];

                WatchdogHeartbeat::WatchdogHeartbeat(string statusFile, chrono::milliseconds interval)
                    : mStatusFile(std::move(statusFile)), mInterval(interval)
                {
                    if (!Beat())
                    {
                        LOGM_WARN(TAG, "Could not write watchdog status file %s", mStatusFile.c_str());
                    }
                    mThread = thread(&WatchdogHeartbeat::Run, this);
                }

                WatchdogHeartbeat::~WatchdogHeartbeat()
                {
                    {
                        lock_guard<mutex> lock(mMutex);
                        mStop = true;
                    }
                    mStopCondition.notify_all();
                    if (mThread.joinable())
                    {
                        mThread.join();
                    }
                }

                long WatchdogHeartbeat::UptimeSeconds()
                {
                    timespec now{};
#if defined(CLOCK_BOOTTIME)
                    if (clock_gettime(CLOCK_BOOTTIME, &now) == 0)
                    {
                        return static_cast<long>(now.tv_sec);
                    }
#endif
                    clock_gettime(CLOCK_MONOTONIC, &now);
                    return static_cast<long>(now.tv_sec);
                }

                bool WatchdogHeartbeat::Beat() const
                {
                    const string tmpFile = mStatusFile + ".tmp";
                    {
                        ofstream out(tmpFile, ios::trunc);
                        if (!out)
                        {
                            return false;
                        }
                        out << UptimeSeconds() << '\n';
                        if (!out)
                        {
                            return false;
                        }
                    }
                    return rename(tmpFile.c_str(), mStatusFile.c_str()) == 0;
                }

                void WatchdogHeartbeat::Run()
                {
                    bool lastBeatFailed = false;
                    unique_lock<mutex> lock(mMutex);
                    while (!mStopCondition.wait_for(lock, mInterval, [this] { return mStop; }))
                    {
                        bool ok = Beat();
                        // Log only on state changes so a missing directory does not flood the log
                        if (!ok && !lastBeatFailed)
                        {
                            LOGM_WARN(TAG, "Could not write watchdog status file %s", mStatusFile.c_str());
                        }
                        lastBeatFailed = !ok;
                    }
                }
            } // namespace Util
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws
