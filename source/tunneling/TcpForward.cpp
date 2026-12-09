// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

#include "TcpForward.h"
#include "../logging/LoggerFactory.h"
#include <aws/common/task_scheduler.h>
#include <aws/crt/io/SocketOptions.h>
#include <aws/io/event_loop.h>

#include <condition_variable>
#include <mutex>

using namespace std;
using namespace Aws::Iot::DeviceClient::Logging;

namespace Aws
{
    namespace Iot
    {
        namespace DeviceClient
        {
            namespace SecureTunneling
            {
                constexpr char TcpForward::TAG[];
                constexpr char TcpForward::DEFAULT_ADDRESS[];

                TcpForward::TcpForward(
                    std::shared_ptr<SharedCrtResourceManager> sharedCrtResourceManager,
                    uint16_t port,
                    const OnTcpForwardDataReceive &onTcpForwardDataReceive,
                    const std::string &address)
                    : mSharedCrtResourceManager(sharedCrtResourceManager), mPort(port), mAddress(address),
                      mOnTcpForwardDataReceive(onTcpForwardDataReceive)
                {
                    AWS_ZERO_STRUCT(mSocket);
                    Aws::Crt::Io::SocketOptions socketOptions;
                    aws_socket_init(&mSocket, sharedCrtResourceManager->getAllocator(), &socketOptions.GetImpl());

                    aws_byte_buf_init(&mSendBuffer, sharedCrtResourceManager->getAllocator(), 1);
                    mSocketInitialized = true;
                }

                TcpForward::TcpForward(
                    std::shared_ptr<SharedCrtResourceManager> sharedCrtResourceManager,
                    uint16_t port)
                    : mSharedCrtResourceManager(sharedCrtResourceManager), mPort(port)
                {
                }

                TcpForward::~TcpForward()
                {
                    // Always, not only once connected: a stream reset while the connect was still in flight (e.g.
                    // an ECI client that connected to the proxy and closed at once) left the socket open with the
                    // connect pending, and its callback then ran on this freed object and crashed the client.
                    if (mSocketInitialized)
                    {
                        CloseSocket();
                    }
                }

                namespace
                {
                    struct CloseTask
                    {
                        aws_task task{};
                        aws_socket *socket{nullptr};
                        std::mutex mutex;
                        std::condition_variable done;
                        bool closed{false};
                    };

                    void sCloseOnEventLoop(aws_task *, void *arg, aws_task_status)
                    {
                        auto *close = static_cast<CloseTask *>(arg);
                        aws_socket_close(close->socket);
                        std::lock_guard<std::mutex> lock(close->mutex);
                        close->closed = true;
                        close->done.notify_one();
                    }
                } // namespace

                void TcpForward::CloseSocket()
                {
                    aws_event_loop *eventLoop = mSocket.event_loop;
                    if (eventLoop != nullptr && !aws_event_loop_thread_is_callers_thread(eventLoop))
                    {
                        // Usually called on the loop already (stream reset callbacks run on it); from another thread
                        // (e.g. shutting down), close it there and wait
                        CloseTask close;
                        close.socket = &mSocket;
                        aws_task_init(&close.task, sCloseOnEventLoop, &close, "tcp_forward_close");
                        std::unique_lock<std::mutex> lock(close.mutex);
                        aws_event_loop_schedule_task_now(eventLoop, &close.task);
                        close.done.wait(lock, [&close] { return close.closed; });
                    }
                    else
                    {
                        aws_socket_close(&mSocket);
                    }
                    aws_socket_clean_up(&mSocket);
                    aws_byte_buf_clean_up(&mSendBuffer);
                    mConnected = false;
                }

                int TcpForward::Connect()
                {
                    aws_socket_endpoint endpoint{};
                    LOGM_DEBUG(TAG, "Connecting TcpForward to %s:%u", mAddress.c_str(), mPort);
                    snprintf(endpoint.address, AWS_ADDRESS_MAX_LEN, "%s", mAddress.c_str());
                    endpoint.port = mPort;

                    aws_event_loop *eventLoop = mSharedCrtResourceManager->getNextEventLoop();

                    aws_socket_connect_options connect_options{};
                    connect_options.remote_endpoint = &endpoint;
                    connect_options.event_loop = eventLoop;
                    connect_options.on_connection_result = sOnConnectionResult;
                    connect_options.user_data = this;

                    aws_socket_connect(&mSocket, &connect_options);

                    return 0;
                }

                int TcpForward::SendData(const Crt::ByteCursor &data)
                {
                    if (!mConnected)
                    {
                        LOG_DEBUG(TAG, "Not connected yet. Saving the data to send");
                        aws_byte_buf_append_dynamic(&mSendBuffer, &data);
                        return 0;
                    }

                    aws_socket_write(&mSocket, &data, sOnWriteCompleted, this);
                    return 0;
                }

                void TcpForward::sOnConnectionResult(struct aws_socket *socket, int error_code, void *user_data)
                {
                    auto *self = static_cast<TcpForward *>(user_data);
                    self->OnConnectionResult(socket, error_code);
                }

                void TcpForward::sOnWriteCompleted(
                    struct aws_socket *socket,
                    int error_code,
                    size_t bytes_written,
                    void *user_data)
                {
                    auto *self = static_cast<TcpForward *>(user_data);
                    self->OnWriteCompleted(socket, error_code, bytes_written);
                }

                void TcpForward::sOnReadable(struct aws_socket *socket, int error_code, void *user_data)
                {
                    auto *self = static_cast<TcpForward *>(user_data);
                    self->OnReadable(socket, error_code);
                }

                void TcpForward::OnConnectionResult(struct aws_socket *, int error_code)
                {
                    LOG_DEBUG(TAG, "TcpForward::OnConnectionResult");
                    if (error_code)
                    {
                        LOGM_ERROR(TAG, "TcpForward::OnConnectionResult error_code=%d", error_code);
                    }
                    else
                    {
                        aws_socket_subscribe_to_readable_events(&mSocket, sOnReadable, this);

                        mConnected = true;
                        FlushSendBuffer();
                    }
                }

                void TcpForward::OnWriteCompleted(struct aws_socket *, int error_code, size_t bytes_written) const
                {
                    if (error_code)
                    {
                        LOGM_ERROR(
                            TAG,
                            "TcpForward::OnWriteCompleted error_code=%d, bytes_written=%d",
                            error_code,
                            bytes_written);
                    }
                }

                void TcpForward::OnReadable(struct aws_socket *, int error_code)
                {
                    LOGM_DEBUG(TAG, "TcpForward::OnReadable error_code=%d", error_code);

                    Aws::Crt::ByteBuf everything; // For cumulating everything available
                    aws_byte_buf_init(&everything, mSharedCrtResourceManager->getAllocator(), 0);

                    constexpr size_t chunkCapacity = 1024;
                    Aws::Crt::ByteBuf chunk;
                    aws_byte_buf_init(&chunk, mSharedCrtResourceManager->getAllocator(), chunkCapacity);
                    size_t amountRead = 0;
                    do
                    {
                        aws_byte_buf_reset(&chunk, false);
                        amountRead = 0;
                        if (aws_socket_read(&mSocket, &chunk, &amountRead) == AWS_OP_SUCCESS && amountRead > 0)
                        {
                            aws_byte_cursor chunkCursor = aws_byte_cursor_from_buf(&chunk);
                            aws_byte_buf_append_dynamic(&everything, &chunkCursor);
                        }
                    } while (amountRead > 0);

                    // Send everything
                    mOnTcpForwardDataReceive(everything);

                    aws_byte_buf_clean_up(&chunk);
                    aws_byte_buf_clean_up(&everything);
                }

                void TcpForward::FlushSendBuffer()
                {
                    if (mConnected && mSendBuffer.len > 0)
                    {
                        LOG_DEBUG(TAG, "Flushing send buffer");
                        aws_byte_cursor c = aws_byte_cursor_from_buf(&mSendBuffer);
                        aws_socket_write(&mSocket, &c, sOnWriteCompleted, this);
                        aws_byte_buf_reset(&mSendBuffer, false);
                    }
                }

            } // namespace SecureTunneling
        } // namespace DeviceClient
    } // namespace Iot
} // namespace Aws
