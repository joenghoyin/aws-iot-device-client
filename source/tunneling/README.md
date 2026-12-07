# Secure Tunneling 
 **Notice:** Running the AWS IoT Device Client will incur usage of AWS IoT services, and is likely to incur charges on your AWS account. Please refer the pricing pages for [AWS IoT Core](https://aws.amazon.com/iot-core/pricing/), [AWS IoT Device Management](https://aws.amazon.com/iot-device-management/pricing/), and [AWS IoT Device Defender](https://aws.amazon.com/iot-device-defender/pricing/) for more details.

  * [Secure Tunneling Feature](#secure-tunneling-feature)
    + [Secure Tunneling Feature Configuration Options](#secure-tunneling-feature-configuration-options)
      - [Configuring the Secure Tunneling feature via the command line](#configuring-the-secure-tunneling-feature-via-the-command-line)
      - [Configuring the Secure Tunneling feature via the JSON configuration file](#configuring-the-secure-tunneling-feature-via-the-json-configuration-file)
    + [Supported services (Eguana i.MX6UL gateway)](#supported-services-eguana-imx6ul-gateway)
    + [Example steps to use the Secure Tunneling feature](#example-steps-to-use-the-secure-tunneling-feature)
    + [Policy Permissions](#policy-permissions)
    + [Limitation](#limitation)

[*Back To The Main Readme*](../../README.md)

## Secure Tunneling Feature
The Secure Tunneling feature allows you to gain access to a remote device even if the device is behind a firewall. You may want to remote access to a device to troubleshoot, or update its configuration. For complete reference of Secure Tunneling, please see [here](https://docs.aws.amazon.com/iot/latest/developerguide/secure-tunneling.html).

Without the Device Client, if you wanted secure privileged access to a device by secure tunneling, you would need to build and deploy a compatible binary of [local proxy](https://docs.aws.amazon.com/iot/latest/developerguide/local-proxy.html) onto the device. You'd also need to write, build and deploy [code](https://docs.aws.amazon.com/iot/latest/developerguide/agent-snippet.html) that subscribes to the MQTT new tunnel topic and launches the local proxy. When you use the Device Client, you can skip building the local proxy for your IoT device and writing code to subscribe to the relevant MQTT topics. You can simply build and deploy the Device Client to your IoT devices and enable the Secure Tunneling feature.

### Secure Tunneling Feature Configuration Options

You can enable or disable the Secure Tunneling feature by a CLI argument or in the configuration file.

`enabled`: Whether or not the Secure Tunneling feature is enabled (True/False). If not specified, Secure Tunneling feature is enabled by default.

#### Configuring the Secure Tunneling feature via the command line
```
$ ./aws-iot-device-client --enable-tunneling [true|false]
```

#### Configuring the Secure Tunneling feature via the JSON configuration file
```
{
  ...
  "tunneling": {
    "enabled": [true|false]
  }
  ...
}
```

### Supported services (Eguana i.MX6UL gateway)

The service ID in the tunnel's destination config decides where the Device Client forwards traffic
(see `GatewayServices.h`). Some services need a local server, which the Device Client starts before the
tunnel opens if nothing is listening yet.

| Service | Destination | Started on demand |
|---|---|---|
| `SSH` | `10.3.2.1:22` | dropbear, via `/etc/init.d/dropbear start` |
| `GW` | `10.3.2.1:8080` (gateway web UI) | — |
| `TIVA` | `169.254.0.5:502` when `eth3` is up | — |
| `TIVA` | `10.3.2.1:502` when `eth3` is down | `stty` on `/dev/ttys/rs485_1`, then a `socat` TCP-to-RS485 bridge bound to 10.3.2.1 |
| `TIVA_0` … `TIVA_9` | `169.254.0.6` … `169.254.0.15`, port 502 (Interlake nodes; `TIVA_0` is the master) | — |
| `TIVA_<ip>[:<port>]` | that TIVA, e.g. `TIVA_169-254-0-106:502` → `169.254.0.106:502`; port defaults to 502 | — |
| `VNC` | `127.0.0.1:5900` | — |

For `TIVA_<ip>`, the address must be in `169.254.0.5` … `169.254.0.254`. AWS only allows `[a-zA-Z0-9:_-]`
in service IDs, so separate the octets with `-` when opening a tunnel. The dotted form
(`TIVA_169.254.0.106:502`) is also understood, but AWS rejects it in the tunnel's destination config.

The gateway watchdog stops dropbear after 15 minutes; the next SSH tunnel starts it again. The `socat`
bridge keeps running after the tunnel closes.

The Device Client also writes the system uptime to `/var/run/watchdog.aws-iot-device-client` every minute
(`WatchdogHeartbeat.h`). The gateway's watchdog reboots the board if that value is more than 30 minutes old.

### Example steps to use the Secure Tunneling feature
Here is a sample workflow to access a remote device using the Secure Tunneling feature.

On the remote device:
1. Deploy and run the Device Client with Secure Tunneling feature enabled

On your laptop:
1. Create a new secure tunnel on the AWS Console
2. Copy the source access token
3. Start the [local proxy](https://github.com/aws-samples/aws-iot-securetunneling-localproxy/blob/master/README.md#options-set-via-command-line-arguments) with the source access token. For example:  
```
$ ./localproxy -r us-east-1 -s 8080 --destination-client-type V1 -t <source token>
```
4. Start the SSH client but connect to the local proxy listening port. For example:
```
$ ssh -p 8080 <remote_user_name>@localhost
```

### Policy Permissions
In order to use the Secure Tunneling feature the device must first have permission to connect to IoT Core. 
The device must also be able to subscribe to and receive messages on the Secure Tunneling notify topic in order to receive the destination token.
The example policy below demonstrates the minimum permissions required to run the Secure Tunneling feature. Simply replace the `<region>` and `<accountId`> with the correct values.
```
{
  "Version": "2012-10-17",
  "Statement": [
    {
      "Effect": "Allow",
      "Action": "iot:Connect",
      "Resource": [
      "arn:aws:iot:<region>:<accountId>:client/${iot:Connection.Thing.ThingName}"
      ]
    },

    {
      "Effect": "Allow",
      "Action": "iot:Subscribe",
      "Resource": [
      "arn:aws:iot:<region>:<accountId>:topicfilter/$aws/things/${iot:Connection.Thing.ThingName}/tunnels/notify"
      ]
    },
    {
      "Effect": "Allow",
      "Action": "iot:Receive",
      "Resource": [
      "arn:aws:iot:<region>:<accountId>:topic/$aws/things/${iot:Connection.Thing.ThingName}/tunnels/notify"
      ]
    }
  ]
}
```

### Limitation
The Secure Tunneling feature within the AWS IoT Device Client currently does not support [multiplex data streams](https://docs.aws.amazon.com/iot/latest/developerguide/multiplexing.html). However the feature supports multiple tunnels each with a single data streams.

[*Back To The Top*](#)
