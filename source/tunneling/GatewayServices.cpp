// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "GatewayServices.h"

#include <arpa/inet.h>
#include <cctype>
#include <fstream>

using namespace std;

namespace Aws
{
    namespace Iot
    {
        namespace DeviceClient
        {
            namespace SecureTunneling
            {
                constexpr char GatewayServices::GATEWAY_ADDRESS[];
                constexpr char GatewayServices::LOOPBACK_ADDRESS[];
                constexpr uint16_t GatewayServices::SSH_PORT;
                constexpr uint16_t GatewayServices::GW_PORT;
                constexpr uint16_t GatewayServices::TIVA_PORT;
                constexpr uint16_t GatewayServices::VNC_PORT;
                constexpr char GatewayServices::TIVA_TCP_ADDRESS[];
                constexpr int GatewayServices::MAX_INTERLAKE_SYSTEMS;
                constexpr int GatewayServices::INTERLAKE_FIRST_HOST_ID;
                constexpr int GatewayServices::TIVA_MIN_HOST_ID;
                constexpr int GatewayServices::TIVA_MAX_HOST_ID;
                constexpr char GatewayServices::TIVA_LINK_STATE_FILE[];
                constexpr char GatewayServices::TIVA_RS485_DEVICE[];

                namespace
                {
                    constexpr char INTERLAKE_PREFIX[] = "TIVA_";
                    constexpr char INTERLAKE_SUBNET_PREFIX[] = "169.254.0.";
                } // namespace

                bool GatewayServices::Resolve(
                    const string &service,
                    ServiceDestination &destination,
                    const function<bool()> &isTivaTcpLinkUp)
                {
                    if (service == "SSH")
                    {
                        destination = ServiceDestination(GATEWAY_ADDRESS, SSH_PORT, LocalServer::DROPBEAR);
                        return true;
                    }
                    if (service == "GW")
                    {
                        destination = ServiceDestination(GATEWAY_ADDRESS, GW_PORT, LocalServer::NONE);
                        return true;
                    }
                    if (service == "TIVA")
                    {
                        if (isTivaTcpLinkUp && isTivaTcpLinkUp())
                        {
                            destination = ServiceDestination(TIVA_TCP_ADDRESS, TIVA_PORT, LocalServer::NONE);
                        }
                        else
                        {
                            destination = ServiceDestination(GATEWAY_ADDRESS, TIVA_PORT, LocalServer::RS485_BRIDGE);
                        }
                        return true;
                    }
                    int index = 0;
                    if (ParseInterlakeIndex(service, index))
                    {
                        destination = ServiceDestination(
                            INTERLAKE_SUBNET_PREFIX + to_string(INTERLAKE_FIRST_HOST_ID + index),
                            TIVA_PORT,
                            LocalServer::NONE);
                        return true;
                    }
                    if (ParseExplicitTivaDestination(service, destination))
                    {
                        return true;
                    }
                    if (service == "VNC")
                    {
                        destination = ServiceDestination(LOOPBACK_ADDRESS, VNC_PORT, LocalServer::NONE);
                        return true;
                    }
                    return false;
                }

                bool GatewayServices::ParseInterlakeIndex(const string &service, int &index)
                {
                    const string prefix = INTERLAKE_PREFIX;
                    if (service.size() <= prefix.size() || service.compare(0, prefix.size(), prefix) != 0)
                    {
                        return false;
                    }
                    const string digits = service.substr(prefix.size());
                    if (digits.size() > 2)
                    {
                        return false;
                    }
                    for (char c : digits)
                    {
                        if (!isdigit(static_cast<unsigned char>(c)))
                        {
                            return false;
                        }
                    }
                    // Reject leading zeros such as "TIVA_01" so each system has exactly one service ID
                    if (digits.size() > 1 && digits[0] == '0')
                    {
                        return false;
                    }
                    index = stoi(digits);
                    return index < MAX_INTERLAKE_SYSTEMS;
                }

                bool GatewayServices::ParseExplicitTivaDestination(
                    const string &service,
                    ServiceDestination &destination)
                {
                    const string prefix = INTERLAKE_PREFIX;
                    if (service.size() <= prefix.size() || service.compare(0, prefix.size(), prefix) != 0)
                    {
                        return false;
                    }
                    string host = service.substr(prefix.size());

                    // Optional ":<port>" suffix
                    uint16_t port = TIVA_PORT;
                    const size_t colon = host.find(':');
                    if (colon != string::npos)
                    {
                        const string digits = host.substr(colon + 1);
                        host = host.substr(0, colon);
                        if (digits.empty() || digits.size() > 5 || digits[0] == '0')
                        {
                            return false;
                        }
                        for (char c : digits)
                        {
                            if (!isdigit(static_cast<unsigned char>(c)))
                            {
                                return false;
                            }
                        }
                        const long value = stol(digits);
                        if (value > 65535)
                        {
                            return false;
                        }
                        port = static_cast<uint16_t>(value);
                    }

                    // AWS service IDs cannot contain '.', so octets may also be separated by '-'.
                    // Accept one separator style per ID, not a mix.
                    const bool hasDot = host.find('.') != string::npos;
                    const bool hasDash = host.find('-') != string::npos;
                    if (hasDot == hasDash)
                    {
                        return false;
                    }
                    if (hasDash)
                    {
                        for (char &c : host)
                        {
                            if (c == '-')
                            {
                                c = '.';
                            }
                        }
                    }

                    // inet_pton takes strict dotted decimal only (four octets, no leading zeros)
                    in_addr addr{};
                    if (inet_pton(AF_INET, host.c_str(), &addr) != 1)
                    {
                        return false;
                    }
                    const auto *octets = reinterpret_cast<const unsigned char *>(&addr.s_addr);
                    const int hostId = octets[3];
                    if (octets[0] != 169 || octets[1] != 254 || octets[2] != 0 || hostId < TIVA_MIN_HOST_ID ||
                        hostId > TIVA_MAX_HOST_ID)
                    {
                        return false;
                    }

                    destination =
                        ServiceDestination(INTERLAKE_SUBNET_PREFIX + to_string(hostId), port, LocalServer::NONE);
                    return true;
                }

                bool GatewayServices::IsTivaTcpLinkUp()
                {
                    ifstream file(TIVA_LINK_STATE_FILE);
                    string state;
                    return file.is_open() && getline(file, state) && state == "up";
                }

                bool GatewayServices::IsValidAddress(const string &address)
                {
                    in_addr addr{};
                    return inet_pton(AF_INET, address.c_str(), &addr) == 1;
                }
            } // namespace SecureTunneling
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws
