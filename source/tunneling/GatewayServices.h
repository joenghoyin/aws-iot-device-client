// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#ifndef DEVICE_CLIENT_GATEWAYSERVICES_H
#define DEVICE_CLIENT_GATEWAYSERVICES_H

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace Aws
{
    namespace Iot
    {
        namespace DeviceClient
        {
            namespace SecureTunneling
            {
                /**
                 * \brief A local server the Device Client must start before traffic for a service can be forwarded
                 */
                enum class LocalServer
                {
                    /** The destination is always available (or lives on another host). */
                    NONE,
                    /** dropbear SSH server, stopped by default on the gateway. */
                    DROPBEAR,
                    /** socat bridge from a TCP port to the RS485 serial port of the TIVA. */
                    RS485_BRIDGE
                };

                /**
                 * \brief Where traffic for a secure tunneling service is forwarded to
                 */
                struct ServiceDestination
                {
                    ServiceDestination() = default;
                    ServiceDestination(std::string address, uint16_t port, LocalServer localServer)
                        : address(std::move(address)), port(port), localServer(localServer)
                    {
                    }

                    std::string address;
                    uint16_t port{0};
                    LocalServer localServer{LocalServer::NONE};
                };

                /**
                 * \brief Maps secure tunneling service IDs to destinations on the Eguana i.MX6UL gateway.
                 *
                 * | Service           | Destination           | Notes                                              |
                 * |-------------------|-----------------------|----------------------------------------------------|
                 * | SSH               | 10.3.2.1:22           | dropbear is started on demand                       |
                 * | GW                | 10.3.2.1:8080         | gateway web UI (lighttpd, HTTPS)                    |
                 * | TIVA              | 169.254.0.5:502       | when the TIVA Ethernet link (eth3) is up            |
                 * | TIVA              | 10.3.2.1:502          | otherwise: socat bridge to the RS485 port is started|
                 * | TIVA_0 … TIVA_9   | 169.254.0.6 … .15:502 | Interlake multi-node systems; TIVA_0 is the master  |
                 * | TIVA_<ip>[:port]  | <ip>:<port or 502>    | ip 169.254.0.5 … .254, octets joined by '-' or '.'  |
                 * | VNC               | 127.0.0.1:5900        | upstream default                                    |
                 */
                class GatewayServices
                {
                  public:
                    /**
                     * \brief Address of the gateway's local interface, where dropbear, lighttpd and the RS485
                     * bridge listen
                     */
                    static constexpr char GATEWAY_ADDRESS[] = "10.3.2.1";

                    static constexpr char LOOPBACK_ADDRESS[] = "127.0.0.1";

                    static constexpr uint16_t SSH_PORT = 22;
                    static constexpr uint16_t GW_PORT = 8080;
                    static constexpr uint16_t TIVA_PORT = 502;
                    static constexpr uint16_t VNC_PORT = 5900;

                    /**
                     * \brief Address of the TIVA when it is connected over Ethernet
                     */
                    static constexpr char TIVA_TCP_ADDRESS[] = "169.254.0.5";

                    /**
                     * \brief Interlake systems are numbered from TIVA_0 to TIVA_<MAX_INTERLAKE_SYSTEMS - 1>
                     */
                    static constexpr int MAX_INTERLAKE_SYSTEMS = 10;

                    /**
                     * \brief Last octet of TIVA_0's address (169.254.0.6); TIVA_n is .6 + n
                     */
                    static constexpr int INTERLAKE_FIRST_HOST_ID = 6;

                    /**
                     * \brief Range of the last octet accepted in an explicit TIVA_<address> service ID
                     * (169.254.0.5 to 169.254.0.254)
                     */
                    static constexpr int TIVA_MIN_HOST_ID = 5;
                    static constexpr int TIVA_MAX_HOST_ID = 254;

                    /**
                     * \brief Link state of the TIVA Ethernet interface; "up" means TIVA is reached over TCP
                     */
                    static constexpr char TIVA_LINK_STATE_FILE[] = "/sys/class/net/eth3/operstate";

                    /**
                     * \brief Serial device of the TIVA RS485 connection
                     */
                    static constexpr char TIVA_RS485_DEVICE[] = "/dev/ttys/rs485_1";

                    /**
                     * \brief Look up where a service's traffic should go.
                     *
                     * @param service the service ID from the tunnel notification (case-sensitive)
                     * @param destination set to the destination when the service is supported
                     * @param isTivaTcpLinkUp called only for "TIVA", to choose between Ethernet and RS485
                     * @return true if the service is supported
                     */
                    static bool Resolve(
                        const std::string &service,
                        ServiceDestination &destination,
                        const std::function<bool()> &isTivaTcpLinkUp = IsTivaTcpLinkUp);

                    /**
                     * \brief Whether the TIVA Ethernet link is up, read from TIVA_LINK_STATE_FILE
                     */
                    static bool IsTivaTcpLinkUp();

                    /**
                     * \brief Check that a string is a dotted-decimal IPv4 address
                     */
                    static bool IsValidAddress(const std::string &address);

                  private:
                    /**
                     * \brief Parse "TIVA_<n>" into n
                     *
                     * @return true if service is TIVA_<n> with 0 <= n < MAX_INTERLAKE_SYSTEMS
                     */
                    static bool ParseInterlakeIndex(const std::string &service, int &index);

                    /**
                     * \brief Parse "TIVA_<address>[:<port>]" where address is 169.254.0.5 to 169.254.0.254, written
                     * with '.' or '-' between octets (AWS service IDs cannot contain '.'). Port defaults to 502.
                     *
                     * @return true if service names a TIVA address in range and a valid port
                     */
                    static bool ParseExplicitTivaDestination(
                        const std::string &service,
                        ServiceDestination &destination);
                };
            } // namespace SecureTunneling
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws

#endif // DEVICE_CLIENT_GATEWAYSERVICES_H
