// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#ifndef AWS_IOT_DEVICE_CLIENT_WATCHDOGHEARTBEAT_H
#define AWS_IOT_DEVICE_CLIENT_WATCHDOGHEARTBEAT_H

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace Aws
{
    namespace Iot
    {
        namespace DeviceClient
        {
            namespace Util
            {
                /**
                 * \brief Periodically writes the system uptime (in whole seconds) to a status file so an external
                 * watchdog can tell the Device Client is alive.
                 *
                 * On the Eguana gateway, /etc/watchdog.d/aws-iot-device-client-check.sh reads
                 * /var/run/watchdog.aws-iot-device-client and reboots the board if the value falls more than 30
                 * minutes behind /proc/uptime while the client's pid file exists.
                 *
                 * The file is written to a temporary name and renamed, so readers never see a partial value.
                 */
                class WatchdogHeartbeat
                {
                  public:
                    static constexpr char DEFAULT_STATUS_FILE[] = "/var/run/watchdog.aws-iot-device-client";
                    static constexpr int DEFAULT_INTERVAL_SECONDS = 60;

                    /**
                     * \brief Write the status file once now and then every interval until destroyed
                     *
                     * @param statusFile path of the status file
                     * @param interval time between writes
                     */
                    explicit WatchdogHeartbeat(
                        std::string statusFile = DEFAULT_STATUS_FILE,
                        std::chrono::milliseconds interval = std::chrono::seconds(DEFAULT_INTERVAL_SECONDS));

                    /**
                     * \brief Stops the heartbeat thread. The status file is left in place.
                     */
                    ~WatchdogHeartbeat();

                    WatchdogHeartbeat(const WatchdogHeartbeat &) = delete;
                    WatchdogHeartbeat &operator=(const WatchdogHeartbeat &) = delete;

                    /**
                     * \brief Write the current uptime to the status file
                     *
                     * @return true if the file was written
                     */
                    bool Beat() const;

                    /**
                     * \brief Seconds since boot, the same clock /proc/uptime reports
                     */
                    static long UptimeSeconds();

                  private:
                    static constexpr char TAG[] = "WatchdogHeartbeat.cpp";

                    void Run();

                    const std::string mStatusFile;
                    const std::chrono::milliseconds mInterval;
                    std::mutex mMutex;
                    std::condition_variable mStopCondition;
                    bool mStop{false};
                    std::thread mThread;
                };
            } // namespace Util
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws

#endif // AWS_IOT_DEVICE_CLIENT_WATCHDOGHEARTBEAT_H
