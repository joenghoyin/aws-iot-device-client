// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "SecureTunnelWrapper.h"

using namespace Aws;
using namespace Aws::Iot;
using namespace Aws::Iot::DeviceClient;
using namespace Aws::Iot::DeviceClient::SecureTunneling;

SecureTunnelWrapper::SecureTunnelWrapper(
    Aws::Crt::Allocator *allocator,
    Aws::Crt::Io::ClientBootstrap *bootstrap,
    const Aws::Crt::Io::SocketOptions &socketOptions,
    const std::string &accessToken,
    aws_secure_tunneling_local_proxy_mode localProxyMode,
    const std::string &endpoint,
    const std::string &rootCa,
    const Aws::Iotsecuretunneling::OnConnectionComplete &onConnectionComplete,
    const Aws::Iotsecuretunneling::OnConnectionShutdown &onConnectionShutdown,
    const Aws::Iotsecuretunneling::OnSendDataComplete &onSendDataComplete,
    const Aws::Iotsecuretunneling::OnDataReceive &onDataReceive,
    const Aws::Iotsecuretunneling::OnStreamStarted &onStreamStarted,
    const Aws::Iotsecuretunneling::OnStreamReset &onStreamReset,
    const Aws::Iotsecuretunneling::OnSessionReset &onSessionReset)
    : secureTunnel((Aws::Iotsecuretunneling::SecureTunnelBuilder(
                        allocator,
                        *bootstrap,
                        socketOptions,
                        accessToken,
                        localProxyMode,
                        endpoint))
                       .WithRootCa(rootCa)
                       .WithOnConnectionComplete(onConnectionComplete)
                       .WithOnConnectionShutdown(onConnectionShutdown)
                       .WithOnSendDataComplete(onSendDataComplete)
                       .WithOnDataReceive(onDataReceive)
                       .WithOnStreamStarted(onStreamStarted)
                       .WithOnStreamReset(onStreamReset)
                       .WithOnSessionReset(onSessionReset)
                       .Build()),
      mAllocator(allocator)
{
}

SecureTunnelWrapper::SecureTunnelWrapper(
    Aws::Crt::Allocator *allocator,
    Aws::Crt::Io::ClientBootstrap *bootstrap,
    const Aws::Crt::Io::SocketOptions &socketOptions,
    const Aws::Crt::Http::HttpClientConnectionProxyOptions &proxyOptions,
    const std::string &accessToken,
    aws_secure_tunneling_local_proxy_mode localProxyMode,
    const std::string &endpoint,
    const std::string &rootCa,
    const Aws::Iotsecuretunneling::OnConnectionComplete &onConnectionComplete,
    const Aws::Iotsecuretunneling::OnConnectionShutdown &onConnectionShutdown,
    const Aws::Iotsecuretunneling::OnSendDataComplete &onSendDataComplete,
    const Aws::Iotsecuretunneling::OnDataReceive &onDataReceive,
    const Aws::Iotsecuretunneling::OnStreamStarted &onStreamStarted,
    const Aws::Iotsecuretunneling::OnStreamReset &onStreamReset,
    const Aws::Iotsecuretunneling::OnSessionReset &onSessionReset)
    : secureTunnel((Aws::Iotsecuretunneling::SecureTunnelBuilder(
                        allocator,
                        *bootstrap,
                        socketOptions,
                        accessToken,
                        localProxyMode,
                        endpoint))
                       .WithHttpClientConnectionProxyOptions(proxyOptions)
                       .WithRootCa(rootCa)
                       .WithOnConnectionComplete(onConnectionComplete)
                       .WithOnConnectionShutdown(onConnectionShutdown)
                       .WithOnSendDataComplete(onSendDataComplete)
                       .WithOnDataReceive(onDataReceive)
                       .WithOnStreamStarted(onStreamStarted)
                       .WithOnStreamReset(onStreamReset)
                       .WithOnSessionReset(onSessionReset)
                       .Build()),
      mAllocator(allocator)
{
}

int SecureTunnelWrapper::Connect()
{
    if (!secureTunnel)
    {
        return AWS_OP_ERR;
    }
    return secureTunnel->Connect();
}

int SecureTunnelWrapper::Close()
{
    if (!secureTunnel)
    {
        return AWS_OP_ERR;
    }
    return secureTunnel->Close();
}

int SecureTunnelWrapper::SendData(const Aws::Crt::ByteCursor &data)
{
    if (!secureTunnel)
    {
        return AWS_OP_ERR;
    }
    return secureTunnel->SendData(data);
}

int SecureTunnelWrapper::SendData(
    const std::string &serviceId,
    uint32_t connectionId,
    const Aws::Crt::ByteCursor &data)
{
    if (!secureTunnel)
    {
        return AWS_OP_ERR;
    }
    auto message = std::make_shared<Aws::Iotsecuretunneling::Message>(
        data, mAllocator != nullptr ? mAllocator : Aws::Crt::ApiAllocator());
    if (!serviceId.empty())
    {
        message->WithServiceId(aws_byte_cursor_from_c_str(serviceId.c_str()));
    }
    if (connectionId != 0)
    {
        message->WithConnectionId(connectionId);
    }
    return secureTunnel->SendMessage(message);
}

void SecureTunnelWrapper::Shutdown()
{
    if (secureTunnel)
    {
        secureTunnel->Shutdown();
    }
}
bool SecureTunnelWrapper::IsValid()
{
    return secureTunnel && secureTunnel->IsValid();
}
