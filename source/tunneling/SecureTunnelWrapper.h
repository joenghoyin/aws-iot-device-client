// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#ifndef AWS_IOT_DEVICE_CLIENT_SECURETUNNELWRAPPER_H
#define AWS_IOT_DEVICE_CLIENT_SECURETUNNELWRAPPER_H

#include <aws/iotsecuretunneling/SecureTunnel.h>

namespace Aws
{
    namespace Iot
    {
        namespace DeviceClient
        {
            namespace SecureTunneling
            {
                class SecureTunnelWrapper
                {
                  public:
                    SecureTunnelWrapper() = default;
                    virtual ~SecureTunnelWrapper() = default;

                    // Without HTTP Proxy
                    SecureTunnelWrapper(
                        Aws::Crt::Allocator *allocator,
                        Aws::Crt::Io::ClientBootstrap *clientBootstrap,
                        const Aws::Crt::Io::SocketOptions &socketOptions,

                        const std::string &accessToken,
                        aws_secure_tunneling_local_proxy_mode localProxyMode,
                        const std::string &endpointHost,
                        const std::string &rootCa,

                        const Aws::Iotsecuretunneling::OnConnectionComplete &onConnectionComplete,
                        const Aws::Iotsecuretunneling::OnConnectionShutdown &onConnectionShutdown,
                        const Aws::Iotsecuretunneling::OnSendDataComplete &onSendDataComplete,
                        const Aws::Iotsecuretunneling::OnDataReceive &onDataReceive,
                        const Aws::Iotsecuretunneling::OnStreamStarted &onStreamStarted,
                        const Aws::Iotsecuretunneling::OnStreamReset &onStreamReset,
                        const Aws::Iotsecuretunneling::OnSessionReset &onSessionReset);

                    // With HTTP Proxy
                    SecureTunnelWrapper(
                        Aws::Crt::Allocator *allocator,
                        Aws::Crt::Io::ClientBootstrap *clientBootstrap,
                        const Aws::Crt::Io::SocketOptions &socketOptions,
                        const Aws::Crt::Http::HttpClientConnectionProxyOptions &proxyOptions,

                        const std::string &accessToken,
                        aws_secure_tunneling_local_proxy_mode localProxyMode,
                        const std::string &endpointHost,
                        const std::string &rootCa,

                        const Aws::Iotsecuretunneling::OnConnectionComplete &onConnectionComplete,
                        const Aws::Iotsecuretunneling::OnConnectionShutdown &onConnectionShutdown,
                        const Aws::Iotsecuretunneling::OnSendDataComplete &onSendDataComplete,
                        const Aws::Iotsecuretunneling::OnDataReceive &onDataReceive,
                        const Aws::Iotsecuretunneling::OnStreamStarted &onStreamStarted,
                        const Aws::Iotsecuretunneling::OnStreamReset &onStreamReset,
                        const Aws::Iotsecuretunneling::OnSessionReset &onSessionReset);

                    virtual int Connect();

                    virtual int Close();

                    virtual int SendData(const Aws::Crt::ByteCursor &data);

                    /**
                     * \brief Send data on the active stream, tagged with that stream's service ID and connection ID.
                     *
                     * The secure tunnel drops data whose protocol version differs from the stream's: a stream started
                     * with a service ID is V2 (V3 with a connection ID too), and untagged data counts as V1. Pass the
                     * values received in the STREAM START; an empty service ID and connection ID 0 send V1 data.
                     *
                     * @param serviceId service ID of the active stream, or empty for V1
                     * @param connectionId connection ID of the active stream, or 0 for V1 and V2
                     * @param data payload
                     * @return AWS_OP_SUCCESS if the data was queued
                     */
                    virtual int SendData(
                        const std::string &serviceId,
                        uint32_t connectionId,
                        const Aws::Crt::ByteCursor &data);

                    virtual void Shutdown();

                    virtual bool IsValid();

                    std::shared_ptr<Aws::Iotsecuretunneling::SecureTunnel> secureTunnel;

                  protected:
                    /**
                     * \brief Allocator the tunnel was created with, used for outgoing messages
                     */
                    Aws::Crt::Allocator *mAllocator{nullptr};

                  private:
                    /**
                     * \brief Used by the logger to specify that log messages are coming from this class
                     */
                    static constexpr char TAG[] = "SecureTunnelWrapper.cpp";
                };
            } // namespace SecureTunneling
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws

#endif // AWS_IOT_DEVICE_CLIENT_SECURETUNNELWRAPPER_H
