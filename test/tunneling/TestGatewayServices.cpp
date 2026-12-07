// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "../../source/tunneling/GatewayServices.h"
#include "gtest/gtest.h"

using namespace std;
using namespace Aws::Iot::DeviceClient::SecureTunneling;

namespace
{
    bool LinkUp() { return true; }
    bool LinkDown() { return false; }

    ServiceDestination Resolve(const string &service, bool (*linkState)() = LinkDown)
    {
        ServiceDestination destination;
        EXPECT_TRUE(GatewayServices::Resolve(service, destination, linkState)) << service;
        return destination;
    }
} // namespace

TEST(GatewayServices, Ssh)
{
    auto d = Resolve("SSH");
    ASSERT_EQ("10.3.2.1", d.address);
    ASSERT_EQ(22, d.port);
    ASSERT_EQ(LocalServer::DROPBEAR, d.localServer);
}

TEST(GatewayServices, Gw)
{
    auto d = Resolve("GW");
    ASSERT_EQ("10.3.2.1", d.address);
    ASSERT_EQ(8080, d.port);
    ASSERT_EQ(LocalServer::NONE, d.localServer);
}

TEST(GatewayServices, Vnc)
{
    auto d = Resolve("VNC");
    ASSERT_EQ("127.0.0.1", d.address);
    ASSERT_EQ(5900, d.port);
    ASSERT_EQ(LocalServer::NONE, d.localServer);
}

TEST(GatewayServices, TivaOverEthernet)
{
    auto d = Resolve("TIVA", LinkUp);
    ASSERT_EQ("169.254.0.5", d.address);
    ASSERT_EQ(502, d.port);
    ASSERT_EQ(LocalServer::NONE, d.localServer);
}

TEST(GatewayServices, TivaOverRs485)
{
    auto d = Resolve("TIVA", LinkDown);
    ASSERT_EQ("10.3.2.1", d.address);
    ASSERT_EQ(502, d.port);
    ASSERT_EQ(LocalServer::RS485_BRIDGE, d.localServer);
}

TEST(GatewayServices, LinkStateOnlyCheckedForTiva)
{
    int calls = 0;
    auto counter = [&calls] {
        ++calls;
        return true;
    };
    ServiceDestination d;
    GatewayServices::Resolve("SSH", d, counter);
    GatewayServices::Resolve("TIVA_2", d, counter);
    ASSERT_EQ(0, calls);
    GatewayServices::Resolve("TIVA", d, counter);
    ASSERT_EQ(1, calls);
}

TEST(GatewayServices, InterlakeNodes)
{
    for (int i = 0; i < GatewayServices::MAX_INTERLAKE_SYSTEMS; ++i)
    {
        auto d = Resolve("TIVA_" + to_string(i));
        ASSERT_EQ("169.254.0." + to_string(6 + i), d.address);
        ASSERT_EQ(502, d.port);
        ASSERT_EQ(LocalServer::NONE, d.localServer);
    }
}

TEST(GatewayServices, Unsupported)
{
    for (const string service : {"", "ssh", "HTTP", "TIVA_", "TIVA_10", "TIVA_01", "TIVA_-1", "TIVA_1x", "TIVA_TCP"})
    {
        ServiceDestination d;
        ASSERT_FALSE(GatewayServices::Resolve(service, d, LinkUp)) << service;
    }
}

TEST(GatewayServices, ValidAddress)
{
    ASSERT_TRUE(GatewayServices::IsValidAddress("10.3.2.1"));
    ASSERT_FALSE(GatewayServices::IsValidAddress(""));
    ASSERT_FALSE(GatewayServices::IsValidAddress("10.3.2"));
    ASSERT_FALSE(GatewayServices::IsValidAddress("localhost"));
}

TEST(GatewayServices, ExplicitTivaAddress)
{
    // Dotted form, as written by people
    auto d = Resolve("TIVA_169.254.0.106:502");
    ASSERT_EQ("169.254.0.106", d.address);
    ASSERT_EQ(502, d.port);
    ASSERT_EQ(LocalServer::NONE, d.localServer);

    // Hyphen form: the one AWS accepts, since service IDs may only contain [a-zA-Z0-9:_-]
    d = Resolve("TIVA_169-254-0-106:502");
    ASSERT_EQ("169.254.0.106", d.address);
    ASSERT_EQ(502, d.port);

    // Port defaults to 502; other ports are allowed
    d = Resolve("TIVA_169-254-0-200");
    ASSERT_EQ("169.254.0.200", d.address);
    ASSERT_EQ(502, d.port);
    d = Resolve("TIVA_169-254-0-7:1502");
    ASSERT_EQ("169.254.0.7", d.address);
    ASSERT_EQ(1502, d.port);
}

TEST(GatewayServices, ExplicitTivaAddressRange)
{
    ASSERT_EQ("169.254.0.5", Resolve("TIVA_169-254-0-5").address);
    ASSERT_EQ("169.254.0.254", Resolve("TIVA_169-254-0-254").address);
    // The link-state check is never consulted for explicit addresses
    ASSERT_EQ(LocalServer::NONE, Resolve("TIVA_169-254-0-5", LinkDown).localServer);

    for (const string service :
         {"TIVA_169-254-0-4",
          "TIVA_169-254-0-255",
          "TIVA_169-254-1-10",
          "TIVA_10-3-2-1",
          "TIVA_192-168-0-10:502",
          "TIVA_127-0-0-1:22"})
    {
        ServiceDestination d;
        ASSERT_FALSE(GatewayServices::Resolve(service, d, LinkUp)) << service;
    }
}

TEST(GatewayServices, ExplicitTivaAddressMalformed)
{
    for (const string service :
         {"TIVA_169-254-0",
          "TIVA_169-254-0-10-1",
          "TIVA_169.254-0-10",
          "TIVA_169-254-0-010",
          "TIVA_169-254-0-10:",
          "TIVA_169-254-0-10:0",
          "TIVA_169-254-0-10:65536",
          "TIVA_169-254-0-10:0502",
          "TIVA_169-254-0-10:50a",
          "TIVA_169-254-0-10:502:1",
          "TIVA_:502",
          "tiva_169-254-0-10"})
    {
        ServiceDestination d;
        ASSERT_FALSE(GatewayServices::Resolve(service, d, LinkUp)) << service;
    }
}
