// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "SecureTunnelingFeature.h"
#include "../logging/LoggerFactory.h"
#include "../util/ProcessUtils.h"
#include "SecureTunnelingContext.h"
#include "TcpForward.h"
#include <aws/crt/mqtt/MqttClient.h>
#include <aws/iotsecuretunneling/SubscribeToTunnelsNotifyRequest.h>
#include <csignal>
#include <memory>
#include <thread>
#include <unistd.h>

using namespace std;
using namespace Aws::Iotsecuretunneling;
using namespace Aws::Iot::DeviceClient::Logging;
using namespace Aws::Iot::DeviceClient::Util;

namespace Aws
{
    namespace Iot
    {
        namespace DeviceClient
        {
            namespace SecureTunneling
            {
                constexpr char SecureTunnelingFeature::TAG[];
                constexpr char SecureTunnelingFeature::NAME[];
                constexpr char SecureTunnelingFeature::DEFAULT_PROXY_ENDPOINT_HOST_FORMAT[];
                constexpr char SecureTunnelingFeature::SSH_SERVER_INIT_SCRIPT[];
                constexpr int SecureTunnelingFeature::LOCAL_SERVER_START_TIMEOUT_MS;
                constexpr int SecureTunnelingFeature::LOCAL_SERVER_LISTEN_TIMEOUT_MS;
                constexpr int SecureTunnelingFeature::RS485_CONFIGURE_TIMEOUT_MS;

                SecureTunnelingFeature::SecureTunnelingFeature() = default;

                SecureTunnelingFeature::~SecureTunnelingFeature() = default;

                int SecureTunnelingFeature::init(
                    shared_ptr<SharedCrtResourceManager> sharedCrtResourceManager,
                    shared_ptr<ClientBaseNotifier> notifier,
                    const PlainConfig &config)
                {
                    sharedCrtResourceManager->initializeAWSHttpLib();

                    this->mSharedCrtResourceManager = sharedCrtResourceManager;
                    mClientBaseNotifier = notifier;

                    LoadFromConfig(config);

                    return 0;
                }

                string SecureTunnelingFeature::getName()
                {
                    return NAME;
                }

                int SecureTunnelingFeature::start()
                {
                    RunSecureTunneling();
                    auto self = static_cast<Feature *>(this);
                    mClientBaseNotifier->onEvent(self, ClientBaseEventNotification::FEATURE_STARTED);
                    return 0;
                }

                int SecureTunnelingFeature::stop()
                {
                    LOG_DEBUG(TAG, "SecureTunnelingFeature::stop");
                    for (auto &c : mContexts)
                    {
                        c->StopSecureTunnel();
                    }

                    auto self = static_cast<Feature *>(this);
                    mClientBaseNotifier->onEvent(self, ClientBaseEventNotification::FEATURE_STOPPED);
                    return 0;
                }

                uint16_t SecureTunnelingFeature::GetPortFromService(const std::string &service)
                {
                    ServiceDestination destination;
                    if (!GatewayServices::Resolve(service, destination))
                    {
                        LOGM_ERROR(TAG, "Requested unsupported service. service=%s", service.c_str());
                        return 0;
                    }
                    return destination.port;
                }

                std::string SecureTunnelingFeature::GetAddressFromService(const std::string &service)
                {
                    ServiceDestination destination;
                    if (!GatewayServices::Resolve(service, destination))
                    {
                        LOGM_ERROR(TAG, "Requested unsupported service. service=%s", service.c_str());
                        return "";
                    }
                    return destination.address;
                }

                bool SecureTunnelingFeature::IsValidPort(int port)
                {
                    return 1 <= port && port <= 65535;
                }

                bool SecureTunnelingFeature::IsValidAddress(const std::string &address)
                {
                    return GatewayServices::IsValidAddress(address);
                }

                void SecureTunnelingFeature::LoadFromConfig(const PlainConfig &config)
                {
                    PlainConfig::HttpProxyConfig proxyConfig = config.httpProxyConfig;

                    if (proxyConfig.httpProxyEnabled)
                    {
                        proxyOptions.HostName = proxyConfig.proxyHost->c_str();
                        proxyOptions.Port = proxyConfig.proxyPort.value();
                        proxyOptions.ProxyConnectionType = Aws::Crt::Http::AwsHttpProxyConnectionType::Tunneling;

                        LOGM_INFO(
                            TAG,
                            "Attempting to establish tunneling connection with proxy: %s:%u",
                            proxyOptions.HostName.c_str(),
                            proxyOptions.Port);

                        if (proxyConfig.httpProxyAuthEnabled)
                        {
                            LOG_INFO(TAG, "Proxy Authentication is enabled");
                            Aws::Crt::Http::HttpProxyStrategyBasicAuthConfig basicAuthConfig;
                            basicAuthConfig.ConnectionType = Aws::Crt::Http::AwsHttpProxyConnectionType::Tunneling;
                            proxyOptions.AuthType = Aws::Crt::Http::AwsHttpProxyAuthenticationType::Basic;
                            basicAuthConfig.Username = proxyConfig.proxyUsername->c_str();
                            basicAuthConfig.Password = proxyConfig.proxyPassword->c_str();
                            proxyOptions.ProxyStrategy =
                                Aws::Crt::Http::HttpProxyStrategy::CreateBasicHttpProxyStrategy(
                                    basicAuthConfig, Aws::Crt::g_allocator);
                        }
                        else
                        {
                            LOG_INFO(TAG, "Proxy Authentication is disabled");
                            proxyOptions.AuthType = Aws::Crt::Http::AwsHttpProxyAuthenticationType::None;
                        }
                    }
                    mThingName = *config.thingName;
                    mRootCa = config.rootCa;
                    mSubscribeNotification = config.tunneling.subscribeNotification;
                    mEndpoint = config.tunneling.endpoint;

                    if (!config.tunneling.subscribeNotification)
                    {
                        auto context = createContext(
                            *config.tunneling.destinationAccessToken,
                            *config.tunneling.region,
                            config.tunneling.address.has_value() ? config.tunneling.address.value()
                                                                 : TcpForward::DEFAULT_ADDRESS,
                            static_cast<uint16_t>(config.tunneling.port.value()));
                        mContexts.push_back(std::move(context));
                    }
                }

                void SecureTunnelingFeature::RunSecureTunneling()
                {
                    LOGM_INFO(TAG, "Running %s!", getName().c_str());

                    if (mSubscribeNotification)
                    {
                        SubscribeToTunnelsNotifyRequest request;
                        request.ThingName = mThingName.c_str();

                        iotSecureTunnelingClient = createClient();

                        iotSecureTunnelingClient->SubscribeToTunnelsNotify(
                            request,
                            AWS_MQTT_QOS_AT_LEAST_ONCE,
                            bind(
                                &SecureTunnelingFeature::OnSubscribeToTunnelsNotifyResponse,
                                this,
                                placeholders::_1,
                                placeholders::_2),
                            bind(&SecureTunnelingFeature::OnSubscribeComplete, this, placeholders::_1));
                    }
                    else
                    {
                        // Access token and region were loaded from config and have already been validated
                        for (auto &c : mContexts)
                        {
                            c->ConnectToSecureTunnel();
                        }
                    }
                }

                void SecureTunnelingFeature::OnSubscribeToTunnelsNotifyResponse(
                    SecureTunnelingNotifyResponse *response,
                    int ioErr)
                {
                    LOG_DEBUG(TAG, "Received MQTT Tunnel Notification");

                    if (ioErr || !response)
                    {
                        LOGM_ERROR(TAG, "OnSubscribeToTunnelsNotifyResponse received error. ioErr=%d", ioErr);
                        return;
                    }

                    for (auto &c : mContexts)
                    {
                        if (c->IsDuplicateNotification(*response))
                        {
                            LOG_INFO(TAG, "Received duplicate MQTT Tunnel Notification. Ignoring...");
                            return;
                        }
                    }

                    string clientMode = response->ClientMode->c_str();
                    if (clientMode != "destination")
                    {
                        LOGM_ERROR(TAG, "Unexpected client mode: %s", clientMode.c_str());
                        return;
                    }

                    if (!response->Services.has_value() || response->Services->empty())
                    {
                        LOG_ERROR(TAG, "no service requested");
                        return;
                    }
                    if (response->Services->size() > 1)
                    {
                        LOG_ERROR(
                            TAG,
                            "Received a multi-port tunnel request, but multi-port tunneling is not currently supported "
                            "by Device Client.");
                        return;
                    }

                    if (!response->ClientAccessToken.has_value() || response->ClientAccessToken->empty())
                    {
                        LOG_ERROR(TAG, "access token cannot be empty");
                        return;
                    }
                    string accessToken = response->ClientAccessToken->c_str();

                    if (!response->Region.has_value() || response->Region->empty())
                    {
                        LOG_ERROR(TAG, "region cannot be empty");
                        return;
                    }
                    string region = response->Region->c_str();

                    string service = response->Services->at(0).c_str();
                    ServiceDestination destination;
                    if (!ResolveService(service, destination))
                    {
                        LOGM_ERROR(TAG, "Requested service is not supported: %s", service.c_str());
                        return;
                    }

                    LOGM_DEBUG(
                        TAG,
                        "Region=%s, Service=%s, Destination=%s:%u",
                        region.c_str(),
                        service.c_str(),
                        destination.address.c_str(),
                        destination.port);

                    switch (destination.localServer)
                    {
                        case LocalServer::DROPBEAR:
                            StartSshServer(destination);
                            break;
                        case LocalServer::RS485_BRIDGE:
                            StartRs485Bridge(destination);
                            break;
                        case LocalServer::NONE:
                            break;
                    }

                    auto context = createContext(accessToken, region, destination.address, destination.port);

                    if (context->ConnectToSecureTunnel())
                    {
                        mContexts.push_back(std::move(context));
                    }
                }

                void SecureTunnelingFeature::OnSubscribeComplete(int ioErr) const
                {
                    LOG_DEBUG(TAG, "Subscribed to tunnel notification topic");

                    if (ioErr)
                    {
                        LOGM_ERROR(TAG, "Couldn't subscribe to tunnel notification topic. ioErr=%d", ioErr);
                        // TODO: Handle subscription error

                        // TODO: UA-5775 - Incorporate the baseClientNotifier onError event
                    }
                }

                string SecureTunnelingFeature::GetEndpoint(const string &region)
                {
                    if (mEndpoint.has_value())
                    {
                        return mEndpoint.value();
                    }

                    string endpoint = FormatMessage(DEFAULT_PROXY_ENDPOINT_HOST_FORMAT, region.c_str());

                    if (region.substr(0, 3) == "cn-")
                    {
                        // Chinese regions have ".cn" at the end:
                        // data.tunneling.iot.<region>.amazonaws.com.cn
                        // Examples of Chinese region name: "cn-north-1", "cn-northwest-1"
                        endpoint = endpoint + ".cn";
                    }

                    return endpoint;
                }

                std::unique_ptr<SecureTunnelingContext> SecureTunnelingFeature::createContext(
                    const std::string &accessToken,
                    const std::string &region,
                    const std::string &address,
                    const uint16_t &port)
                {
                    return std::unique_ptr<SecureTunnelingContext>(new SecureTunnelingContext(
                        mSharedCrtResourceManager,
                        proxyOptions,
                        mRootCa,
                        accessToken,
                        GetEndpoint(region),
                        port,
                        bind(&SecureTunnelingFeature::OnConnectionShutdown, this, placeholders::_1),
                        address));
                }

                std::shared_ptr<AbstractIotSecureTunnelingClient> SecureTunnelingFeature::createClient()
                {
                    return std::make_shared<IotSecureTunnelingClientWrapper>(
                        mSharedCrtResourceManager->getConnection());
                }

                bool SecureTunnelingFeature::ResolveService(const std::string &service, ServiceDestination &destination)
                {
                    return GatewayServices::Resolve(service, destination);
                }

                void SecureTunnelingFeature::StartSshServer(const ServiceDestination &destination)
                {
                    if (ProcessUtils::IsTcpPortOpen(destination.address, destination.port))
                    {
                        LOGM_DEBUG(
                            TAG,
                            "SSH server already listening on %s:%u",
                            destination.address.c_str(),
                            destination.port);
                        return;
                    }
                    if (access(SSH_SERVER_INIT_SCRIPT, R_OK) != 0)
                    {
                        LOGM_WARN(
                            TAG,
                            "Nothing listening on %s:%u and %s not found; not starting an SSH server",
                            destination.address.c_str(),
                            destination.port,
                            SSH_SERVER_INIT_SCRIPT);
                        return;
                    }

                    LOGM_INFO(TAG, "SSH tunnel requested; starting SSH server with %s start", SSH_SERVER_INIT_SCRIPT);
                    // The first start can take a while: the init script generates the host key if it is missing.
                    int exitCode = ProcessUtils::RunCommand(
                        {"/bin/sh", SSH_SERVER_INIT_SCRIPT, "start"}, LOCAL_SERVER_START_TIMEOUT_MS);
                    if (exitCode != 0)
                    {
                        LOGM_WARN(TAG, "%s start exited with %d", SSH_SERVER_INIT_SCRIPT, exitCode);
                    }
                    WaitForLocalServer("SSH server", destination);
                }

                void SecureTunnelingFeature::StartRs485Bridge(const ServiceDestination &destination)
                {
                    if (ProcessUtils::IsTcpPortOpen(destination.address, destination.port))
                    {
                        LOGM_DEBUG(
                            TAG,
                            "RS485 bridge already listening on %s:%u",
                            destination.address.c_str(),
                            destination.port);
                        return;
                    }

                    const string device = GatewayServices::TIVA_RS485_DEVICE;
                    LOGM_INFO(
                        TAG,
                        "TIVA tunnel requested over RS485; bridging %s:%u to %s",
                        destination.address.c_str(),
                        destination.port,
                        device.c_str());

                    int exitCode = ProcessUtils::RunCommand(
                        {"stty", "-F", device, "115200", "cs8", "-cstopb", "-parenb", "-crtscts"},
                        RS485_CONFIGURE_TIMEOUT_MS);
                    if (exitCode != 0)
                    {
                        LOGM_WARN(TAG, "Configuring %s with stty failed (exit code %d)", device.c_str(), exitCode);
                    }

                    // Listen on the gateway address only, so the Modbus port is not opened on external interfaces.
                    const string listen = "TCP-LISTEN:" + to_string(destination.port) + ",bind=" + destination.address +
                                          ",reuseaddr,fork";
                    const string serial = "FILE:" + device + ",nonblock,raw,echo=0";
                    if (!ProcessUtils::SpawnDetached({"socat", listen, serial}))
                    {
                        LOGM_ERROR(TAG, "Failed to start socat for %s", device.c_str());
                        return;
                    }
                    WaitForLocalServer("RS485 bridge", destination);
                }

                void SecureTunnelingFeature::WaitForLocalServer(const char *name, const ServiceDestination &destination)
                {
                    if (ProcessUtils::WaitForTcpPort(
                            destination.address, destination.port, LOCAL_SERVER_LISTEN_TIMEOUT_MS))
                    {
                        LOGM_INFO(
                            TAG, "%s is listening on %s:%u", name, destination.address.c_str(), destination.port);
                        return;
                    }
                    LOGM_ERROR(
                        TAG,
                        "%s is still not listening on %s:%u; opening the tunnel anyway",
                        name,
                        destination.address.c_str(),
                        destination.port);
                }

                void SecureTunnelingFeature::OnConnectionShutdown(SecureTunnelingContext *contextToRemove)
                {
                    LOG_DEBUG(TAG, "SecureTunnelingFeature::OnConnectionShutdown");
                    auto it = find_if(
                        mContexts.begin(),
                        mContexts.end(),
                        [&](const unique_ptr<SecureTunnelingContext> &c) { return c.get() == contextToRemove; });
                    mContexts.erase(std::remove(mContexts.begin(), mContexts.end(), *it));

#if defined(DISABLE_MQTT)
                    LOG_INFO(TAG, "Secure Tunnel closed, component cleaning up open thread");
                    raise(SIGTERM);
#endif
                }

            } // namespace SecureTunneling
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws
