// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "../../source/tunneling/SecureTunnelingContext.h"
#include "../../source/tunneling/SecureTunnelingFeature.h"
#include "inttypes.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include <aws/iotsecuretunneling/IotSecureTunnelingClient.h>
#include <aws/iotsecuretunneling/SubscribeToTunnelsNotifyRequest.h>

using namespace testing;
using namespace std;
using namespace Aws;
using namespace Aws::Crt;
using namespace Aws::Iot;
using namespace Aws::Iotsecuretunneling;
using namespace Aws::Iot::DeviceClient;
using namespace Aws::Iot::DeviceClient::SecureTunneling;

PlainConfig getConfig()
{
    constexpr char jsonString[] = R"(
{
    "endpoint": "endpoint value",
    "cert": "/tmp/aws-iot-device-client-test-file",
    "root-ca": "/tmp/aws-iot-device-client-test/AmazonRootCA1.pem",
    "key": "/tmp/aws-iot-device-client-test-file",
    "thing-name": "thing-name value",
    "tunneling": {
        "enabled": true
    }
})";
    JsonObject jsonObject(jsonString);
    JsonView jsonView = jsonObject.View();

    PlainConfig config;
    config.LoadFromJson(jsonView);

    return config;
}

class MockNotifier : public Aws::Iot::DeviceClient::ClientBaseNotifier
{
  public:
    MOCK_METHOD(
        void,
        onEvent,
        (Aws::Iot::DeviceClient::Feature * feature, Aws::Iot::DeviceClient::ClientBaseEventNotification notification),
        (override));
    MOCK_METHOD(
        void,
        onError,
        (Aws::Iot::DeviceClient::Feature * feature,
         Aws::Iot::DeviceClient::ClientBaseErrorNotification notification,
         const std::string &message),
        (override));
};

class FakeSecureTunnelContext : public SecureTunnelingContext
{
    /**
     * Fake Context only needed to perform a few basic actions which could be hard coded here.
     * If more elaborate testing is required/desired in the future this can be changed to a mock to
     * give dynamic responses.
     */
  public:
    FakeSecureTunnelContext() : SecureTunnelingContext() {}
    ~FakeSecureTunnelContext() = default;
    bool ConnectToSecureTunnel() override { return true; }
    void StopSecureTunnel() override { return; }
    bool IsDuplicateNotification(const SecureTunnelingNotifyResponse &response) override { return true; }
};

class MockSecureTunnelingFeature : public SecureTunnelingFeature
{
  public:
    MockSecureTunnelingFeature() : SecureTunnelingFeature() {}
    MOCK_METHOD(
        std::unique_ptr<SecureTunnelingContext>,
        createContext,
        (const std::string &accessToken,
         const std::string &region,
         const std::string &address,
         const uint16_t &port),
        (override));
    MOCK_METHOD(std::shared_ptr<AbstractIotSecureTunnelingClient>, createClient, (), (override));
    MOCK_METHOD(void, StartSshServer, (const ServiceDestination &destination), (override));
    MOCK_METHOD(void, StartRs485Bridge, (const ServiceDestination &destination), (override));

    // Resolve services with a fixed TIVA link state instead of reading /sys
    bool ResolveService(const std::string &service, ServiceDestination &destination) override
    {
        return GatewayServices::Resolve(service, destination, [this] { return tivaTcpLinkUp; });
    }

    bool tivaTcpLinkUp{false};
};

class MockIotSecureTunnelingClient : public AbstractIotSecureTunnelingClient
{
  public:
    MockIotSecureTunnelingClient() = default;
    MOCK_METHOD(
        void,
        SubscribeToTunnelsNotify,
        (const Iotsecuretunneling::SubscribeToTunnelsNotifyRequest &request,
         Aws::Crt::Mqtt::QOS qos,
         const Iotsecuretunneling::OnSubscribeToTunnelsNotifyResponse &handler,
         const Iotsecuretunneling::OnSubscribeComplete &onSubAck),
        (override));
};

class TestSecureTunnelingFeature : public testing::Test
{
  public:
    void SetUp() override
    {
        manager = shared_ptr<SharedCrtResourceManager>(new SharedCrtResourceManager());
        // Initializing allocator, so we can use CJSON lib from SDK in our unit tests.
        manager->initializeAllocator();

        thingName = Aws::Crt::String("thing-name value");
        secureTunnelingFeature = shared_ptr<MockSecureTunnelingFeature>(new MockSecureTunnelingFeature());
        mockClient = shared_ptr<MockIotSecureTunnelingClient>(new MockIotSecureTunnelingClient());
        notifier = shared_ptr<MockNotifier>(new MockNotifier());
        fakeContext = unique_ptr<FakeSecureTunnelContext>(new FakeSecureTunnelContext());
        response = unique_ptr<SecureTunnelingNotifyResponse>(new SecureTunnelingNotifyResponse());
        config = getConfig();
    }
    Aws::Crt::String thingName;
    shared_ptr<MockIotSecureTunnelingClient> mockClient;
    shared_ptr<MockSecureTunnelingFeature> secureTunnelingFeature;
    shared_ptr<SharedCrtResourceManager> manager;
    shared_ptr<MockNotifier> notifier;
    unique_ptr<FakeSecureTunnelContext> fakeContext;
    unique_ptr<SecureTunnelingNotifyResponse> response;
    PlainConfig config;
};

MATCHER_P(ThingNameEq, ThingName, "Matcher ThingName for all Aws request Objects using Aws::Crt::String")
{
    return arg.ThingName.value() == ThingName;
}

TEST_F(TestSecureTunnelingFeature, GetName)
{
    /**
     * Simple test for getName
     */
    ASSERT_EQ("Secure Tunneling", secureTunnelingFeature->getName());
}

TEST_F(TestSecureTunnelingFeature, Init)
{
    /**
     * Simple init of SecureTunnelingFeature
     */
    ASSERT_EQ(0, secureTunnelingFeature->init(manager, notifier, config));
}

TEST_F(TestSecureTunnelingFeature, CreateSSHContextHappy)
{
    /**
     * Invokes NotifyResponse handler for SSH service, verifies SecureTunnelContext params
     */
    string accessToken = "12345";
    string region = "us-west-2";
    string address = "10.3.2.1";
    uint16_t port = 22;
    Aws::Crt::Vector<Aws::Crt::String> services;
    services.push_back("SSH");

    response->ClientMode = "destination";
    response->Services = services;
    response->ClientAccessToken = accessToken.c_str();
    response->Region = region.c_str();

    {
        // The SSH server must be started before the tunnel context is created
        InSequence seq;
        EXPECT_CALL(*secureTunnelingFeature, StartSshServer(_)).Times(1);
        EXPECT_CALL(*secureTunnelingFeature, createContext(StrEq(accessToken), StrEq(region), StrEq(address), Eq(port)))
            .Times(1)
            .WillOnce(Return(ByMove(std::move(fakeContext))));
    }
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(response.get(), 0), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}

TEST_F(TestSecureTunnelingFeature, CreateVNCContextHappy)
{
    /**
     * Invokes NotifyResponse handler for VNC service, verifies SecureTunnelContext params
     */
    string accessToken = "12345";
    string region = "us-west-2";
    string address = "127.0.0.1";
    uint16_t port = 5900;
    Aws::Crt::Vector<Aws::Crt::String> services;
    services.push_back("VNC");

    response->ClientMode = "destination";
    response->Services = services;
    response->ClientAccessToken = accessToken.c_str();
    response->Region = region.c_str();

    EXPECT_CALL(*secureTunnelingFeature, StartSshServer(_)).Times(0);

    EXPECT_CALL(*secureTunnelingFeature, createContext(StrEq(accessToken), StrEq(region), StrEq(address), Eq(port)))
        .Times(1)
        .WillOnce(Return(ByMove(std::move(fakeContext))));
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(response.get(), 0), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}

TEST_F(TestSecureTunnelingFeature, ResponseNULL)
{
    /**
     * Invokes NotifyResponse handler with null response
     * Expect no creation of SecureTunnelContext
     */
    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, _, _)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(nullptr, 1), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}

TEST_F(TestSecureTunnelingFeature, ResponseIoError)
{
    /**
     * Invokes NotifyResponse handler with error code 1
     * Expect no creation of SecureTunnelContext
     */

    string accessToken = "12345";
    string region = "us-west-2";
    Aws::Crt::Vector<Aws::Crt::String> services;
    services.push_back("SSH");

    response->ClientMode = "destination";
    response->Services = services;
    response->ClientAccessToken = accessToken.c_str();
    response->Region = region.c_str();

    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, _, _)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(response.get(), 1), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}

TEST_F(TestSecureTunnelingFeature, DuplicateResponse)
{
    /**
     * Invokes NotifyResponse with duplicate responses
     * Expect single SecureTunnelingContext
     */
    string accessToken = "12345";
    string region = "us-west-2";
    string address = "10.3.2.1";
    uint16_t port = 22;
    Aws::Crt::Vector<Aws::Crt::String> services;
    services.push_back("SSH");

    response->ClientMode = "destination";
    response->Services = services;
    response->ClientAccessToken = accessToken.c_str();
    response->Region = region.c_str();

    EXPECT_CALL(*secureTunnelingFeature, createContext(StrEq(accessToken), StrEq(region), StrEq(address), Eq(port)))
        .Times(1)
        .WillOnce(Return(ByMove(std::move(fakeContext))));
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    // The duplicate notification is dropped before the SSH server is started again
    EXPECT_CALL(*secureTunnelingFeature, StartSshServer(_)).Times(1);
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(
            DoAll(InvokeArgument<2>(response.get(), 0), InvokeArgument<2>(response.get(), 0), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}

TEST_F(TestSecureTunnelingFeature, MultipleServices)
{
    /**
     * Invokes NotifyResponse with multiple services
     * Expect no SecureTunnelContext (multi-port tunneling unsupported on device client)
     */

    string accessToken = "12345";
    string region = "us-west-2";
    Aws::Crt::Vector<Aws::Crt::String> services;
    services.push_back("SSH");
    services.push_back("VNC");

    response->ClientMode = "destination";
    response->Services = services;
    response->ClientAccessToken = accessToken.c_str();
    response->Region = region.c_str();

    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, _, _)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(response.get(), 1), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}

TEST_F(TestSecureTunnelingFeature, UnsupportedService)
{
    /**
     * Invokes NotifyResponse with zero services
     * Expect no SecureTunnelContext
     */

    string accessToken = "12345";
    string region = "us-west-2";
    Aws::Crt::Vector<Aws::Crt::String> services;
    services.push_back("UnsupportedService");

    response->ClientMode = "destination";
    response->Services = services;
    response->ClientAccessToken = accessToken.c_str();
    response->Region = region.c_str();

    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, _, _)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(response.get(), 1), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}

TEST_F(TestSecureTunnelingFeature, NoServices)
{
    /**
     * Invokes NotifyResponse with zero services
     * Expect no SecureTunnelContext
     */

    string accessToken = "12345";
    string region = "us-west-2";
    Aws::Crt::Vector<Aws::Crt::String> services;

    response->ClientMode = "destination";
    response->Services = services;
    response->ClientAccessToken = accessToken.c_str();
    response->Region = region.c_str();

    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, _, _)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(response.get(), 1), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}

TEST_F(TestSecureTunnelingFeature, SourceMode)
{
    /**
     * Invokes NotifyResponse with in source mode
     * Expect no SecureTunnelContext source ClientMode not supported on Device Client
     */

    string accessToken = "12345";
    string region = "us-west-2";
    Aws::Crt::Vector<Aws::Crt::String> services;
    services.push_back("SSH");

    response->ClientMode = "source";
    response->Services = services;
    response->ClientAccessToken = accessToken.c_str();
    response->Region = region.c_str();

    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, _, _)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createClient()).Times(1).WillOnce(Return(mockClient));
    EXPECT_CALL(*mockClient, SubscribeToTunnelsNotify(ThingNameEq(thingName), AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(response.get(), 1), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    secureTunnelingFeature->init(manager, notifier, config);
    secureTunnelingFeature->start();
    secureTunnelingFeature->stop();
}


/**
 * Delivers a single destination-mode notification for the given service through the mocked client.
 */
static void DeliverNotification(
    const string &service,
    MockSecureTunnelingFeature &feature,
    MockIotSecureTunnelingClient &client,
    shared_ptr<MockIotSecureTunnelingClient> clientPtr,
    shared_ptr<SharedCrtResourceManager> manager,
    shared_ptr<MockNotifier> notifier,
    SecureTunnelingNotifyResponse &response,
    const PlainConfig &config)
{
    Aws::Crt::Vector<Aws::Crt::String> services;
    services.push_back(service.c_str());
    response.ClientMode = "destination";
    response.Services = services;
    response.ClientAccessToken = "12345";
    response.Region = "us-east-2";

    EXPECT_CALL(feature, createClient()).Times(1).WillOnce(Return(clientPtr));
    EXPECT_CALL(client, SubscribeToTunnelsNotify(_, AWS_MQTT_QOS_AT_LEAST_ONCE, _, _))
        .Times(1)
        .WillOnce(DoAll(InvokeArgument<2>(&response, 0), InvokeArgument<3>(0)));
    EXPECT_CALL(*notifier, onEvent(_, _)).Times(2);
    feature.init(manager, notifier, config);
    feature.start();
    feature.stop();
}

TEST_F(TestSecureTunnelingFeature, CreateGWContextHappy)
{
    /**
     * GW goes to the gateway web UI on 10.3.2.1:8080 and needs no local server started
     */
    EXPECT_CALL(*secureTunnelingFeature, StartSshServer(_)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, StartRs485Bridge(_)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, StrEq("10.3.2.1"), Eq(8080)))
        .Times(1)
        .WillOnce(Return(ByMove(std::move(fakeContext))));
    DeliverNotification(
        "GW", *secureTunnelingFeature, *mockClient, mockClient, manager, notifier, *response, config);
}

TEST_F(TestSecureTunnelingFeature, CreateTivaTcpContextWhenLinkUp)
{
    /**
     * With the TIVA Ethernet link up, TIVA goes straight to 169.254.0.5:502
     */
    secureTunnelingFeature->tivaTcpLinkUp = true;
    EXPECT_CALL(*secureTunnelingFeature, StartRs485Bridge(_)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, StrEq("169.254.0.5"), Eq(502)))
        .Times(1)
        .WillOnce(Return(ByMove(std::move(fakeContext))));
    DeliverNotification(
        "TIVA", *secureTunnelingFeature, *mockClient, mockClient, manager, notifier, *response, config);
}

TEST_F(TestSecureTunnelingFeature, CreateTivaRs485ContextWhenLinkDown)
{
    /**
     * Without the Ethernet link, the RS485 bridge is started on 10.3.2.1:502 before the context is created
     */
    secureTunnelingFeature->tivaTcpLinkUp = false;
    {
        InSequence seq;
        EXPECT_CALL(
            *secureTunnelingFeature,
            StartRs485Bridge(AllOf(
                Field(&ServiceDestination::address, StrEq("10.3.2.1")), Field(&ServiceDestination::port, Eq(502)))))
            .Times(1);
        EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, StrEq("10.3.2.1"), Eq(502)))
            .Times(1)
            .WillOnce(Return(ByMove(std::move(fakeContext))));
    }
    DeliverNotification(
        "TIVA", *secureTunnelingFeature, *mockClient, mockClient, manager, notifier, *response, config);
}

TEST_F(TestSecureTunnelingFeature, CreateInterlakeContext)
{
    /**
     * TIVA_<n> goes to Interlake node n at 169.254.0.(6 + n):502
     */
    EXPECT_CALL(*secureTunnelingFeature, StartRs485Bridge(_)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, StrEq("169.254.0.9"), Eq(502)))
        .Times(1)
        .WillOnce(Return(ByMove(std::move(fakeContext))));
    DeliverNotification(
        "TIVA_3", *secureTunnelingFeature, *mockClient, mockClient, manager, notifier, *response, config);
}

TEST_F(TestSecureTunnelingFeature, InterlakeIndexOutOfRange)
{
    /**
     * Only TIVA_0 to TIVA_9 exist; TIVA_10 is rejected
     */
    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, _, _)).Times(0);
    DeliverNotification(
        "TIVA_10", *secureTunnelingFeature, *mockClient, mockClient, manager, notifier, *response, config);
}

TEST_F(TestSecureTunnelingFeature, CreateExplicitTivaAddressContext)
{
    /**
     * TIVA_<ip>:<port> goes straight to that TIVA, without the RS485 bridge
     */
    EXPECT_CALL(*secureTunnelingFeature, StartRs485Bridge(_)).Times(0);
    EXPECT_CALL(*secureTunnelingFeature, createContext(_, _, StrEq("169.254.0.106"), Eq(502)))
        .Times(1)
        .WillOnce(Return(ByMove(std::move(fakeContext))));
    DeliverNotification(
        "TIVA_169-254-0-106:502",
        *secureTunnelingFeature,
        *mockClient,
        mockClient,
        manager,
        notifier,
        *response,
        config);
}
