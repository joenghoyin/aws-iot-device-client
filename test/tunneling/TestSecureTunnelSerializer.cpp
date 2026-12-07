// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

/**
 * Checks the SDK patch in patches/aws-c-iot-large-stream-id.patch: the secure tunnel serializer must encode stream ids
 * that need a 5-byte varint (above 2^28 - 1). iot-tunnel-proxy picks such ids, and without the patch every reply on
 * those streams failed with AWS_ERROR_INVALID_ARGUMENT.
 */

#include "gtest/gtest.h"

#include <aws/common/byte_buf.h>
#include <aws/iotdevice/private/serializer.h>
#include <aws/iotdevice/secure_tunneling.h>

#include <cstring>
#include <string>

namespace
{
    struct Decoded
    {
        bool received{false};
        enum aws_secure_tunnel_message_type type { AWS_SECURE_TUNNEL_MT_UNKNOWN };
        int32_t streamId{0};
        uint32_t connectionId{0};
        std::string serviceId;
        std::string payload;
    };

    Decoded g_decoded;

    void OnMessage(struct aws_secure_tunnel *, struct aws_secure_tunnel_message_view *view)
    {
        g_decoded.received = true;
        g_decoded.type = view->type;
        g_decoded.streamId = view->stream_id;
        g_decoded.connectionId = view->connection_id;
        if (view->service_id != nullptr)
        {
            g_decoded.serviceId.assign(reinterpret_cast<const char *>(view->service_id->ptr), view->service_id->len);
        }
        if (view->payload != nullptr)
        {
            g_decoded.payload.assign(reinterpret_cast<const char *>(view->payload->ptr), view->payload->len);
        }
    }

    /**
     * Serialize a DATA message and decode it again; returns false if serializing fails.
     */
    bool RoundTrip(int32_t streamId, uint32_t connectionId, const char *serviceId, const char *payload)
    {
        g_decoded = Decoded();

        struct aws_byte_cursor payloadCursor = aws_byte_cursor_from_c_str(payload);
        struct aws_byte_cursor serviceIdCursor = aws_byte_cursor_from_c_str(serviceId != nullptr ? serviceId : "");

        struct aws_secure_tunnel_message_view view;
        std::memset(&view, 0, sizeof(view));
        view.type = AWS_SECURE_TUNNEL_MT_DATA;
        view.stream_id = streamId;
        view.connection_id = connectionId;
        view.payload = &payloadCursor;
        if (serviceId != nullptr)
        {
            view.service_id = &serviceIdCursor;
        }

        struct aws_byte_buf buffer;
        std::memset(&buffer, 0, sizeof(buffer));
        if (aws_iot_st_msg_serialize_from_view(&buffer, aws_default_allocator(), &view) != AWS_OP_SUCCESS)
        {
            return false;
        }

        struct aws_byte_cursor cursor = aws_byte_cursor_from_buf(&buffer);
        int result = aws_secure_tunnel_deserialize_message_from_cursor(nullptr, &cursor, OnMessage);
        aws_byte_buf_clean_up(&buffer);
        return result == AWS_OP_SUCCESS;
    }
} // namespace

TEST(SecureTunnelSerializer, SmallStreamId)
{
    ASSERT_TRUE(RoundTrip(1, 0, nullptr, "modbus"));
    ASSERT_TRUE(g_decoded.received);
    ASSERT_EQ(AWS_SECURE_TUNNEL_MT_DATA, g_decoded.type);
    ASSERT_EQ(1, g_decoded.streamId);
    ASSERT_EQ("modbus", g_decoded.payload);
}

TEST(SecureTunnelSerializer, LargestFourByteStreamId)
{
    ASSERT_TRUE(RoundTrip(268435455, 0, nullptr, "x"));
    ASSERT_EQ(268435455, g_decoded.streamId);
}

TEST(SecureTunnelSerializer, StreamIdNeedingFiveBytes)
{
    // The stream id iot-tunnel-proxy used in the failing RS485 TIVA tunnel
    ASSERT_TRUE(RoundTrip(647940609, 0, nullptr, "reply"));
    ASSERT_TRUE(g_decoded.received);
    ASSERT_EQ(647940609, g_decoded.streamId);
    ASSERT_EQ("reply", g_decoded.payload);

    // 2^28 is the first value that needs 5 bytes; the largest positive int32 is the last
    ASSERT_TRUE(RoundTrip(268435456, 0, nullptr, "x"));
    ASSERT_EQ(268435456, g_decoded.streamId);
    ASSERT_TRUE(RoundTrip(2147483647, 0, nullptr, "x"));
    ASSERT_EQ(2147483647, g_decoded.streamId);
}

TEST(SecureTunnelSerializer, LargeStreamIdWithServiceAndConnectionId)
{
    ASSERT_TRUE(RoundTrip(1000000000, 300000000, "TIVA", "reply"));
    ASSERT_EQ(1000000000, g_decoded.streamId);
    ASSERT_EQ(300000000u, g_decoded.connectionId);
    ASSERT_EQ("TIVA", g_decoded.serviceId);
    ASSERT_EQ("reply", g_decoded.payload);
}
