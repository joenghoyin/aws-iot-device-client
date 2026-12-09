// Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
// SPDX-License-Identifier: Apache-2.0

/**
 * TcpForward with a real socket and event loop: a stream reset while the connect is still in flight, or after it
 * succeeded, must close the socket, and no callback may run on the freed TcpForward. A stream reset right after
 * the stream started (an ECI client connecting to the proxy and closing at once) used to leave the socket open with
 * the connect pending, and its callback then ran on the freed object and crashed the Device Client.
 */

#include "../../source/SharedCrtResourceManager.h"
#include "../../source/tunneling/TcpForward.h"
#include "gtest/gtest.h"

#include <aws/common/task_scheduler.h>
#include <aws/crt/Api.h>
#include <aws/io/event_loop.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>

using namespace Aws::Iot::DeviceClient;
using namespace Aws::Iot::DeviceClient::SecureTunneling;

namespace
{
    class LoopResourceManager : public SharedCrtResourceManager
    {
      public:
        LoopResourceManager()
        {
            allocator = aws_default_allocator();
            apiHandle = std::unique_ptr<Aws::Crt::ApiHandle>(new Aws::Crt::ApiHandle(allocator));
            aws_event_loop_group_options options;
            AWS_ZERO_STRUCT(options);
            options.loop_count = 1;
            group = aws_event_loop_group_new(allocator, &options);
            loop = aws_event_loop_group_get_next_loop(group);
        }
        ~LoopResourceManager() override { aws_event_loop_group_release(group); }
        aws_event_loop *getNextEventLoop() override { return loop; }
        aws_allocator *getAllocator() override { return allocator; }

        aws_allocator *allocator{nullptr};
        std::unique_ptr<Aws::Crt::ApiHandle> apiHandle;
        aws_event_loop_group *group{nullptr};
        aws_event_loop *loop{nullptr};
    };

    /** A local TCP listener: the kernel completes connects to it without accept() */
    struct Listener
    {
        int fd{-1};
        uint16_t port{0};
        Listener()
        {
            fd = socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
            listen(fd, 64);
            socklen_t len = sizeof(addr);
            getsockname(fd, reinterpret_cast<sockaddr *>(&addr), &len);
            port = ntohs(addr.sin_port);
        }
        ~Listener() { close(fd); }

        /** Accepts the next connection and tells whether the other side has closed it (read gives 0) */
        bool NextConnectionGetsClosed() const
        {
            int conn = accept(fd, nullptr, nullptr);
            if (conn < 0)
            {
                return false;
            }
            timeval timeout{2, 0};
            setsockopt(conn, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
            char buf[16];
            ssize_t n = recv(conn, buf, sizeof(buf), 0);
            close(conn);
            return n == 0;
        }
    };

    /** Runs f on the event loop thread (where the SDK's stream callbacks run) and waits for it */
    void OnLoop(aws_event_loop *loop, const std::function<void()> &f)
    {
        struct Task
        {
            aws_task task{};
            std::function<void()> f;
            std::promise<void> done;
        } t;
        t.f = f;
        aws_task_init(
            &t.task,
            [](aws_task *, void *arg, aws_task_status) {
                auto *task = static_cast<Task *>(arg);
                task->f();
                task->done.set_value();
            },
            &t,
            "test_on_loop");
        aws_event_loop_schedule_task_now(loop, &t.task);
        t.done.get_future().wait();
    }
} // namespace

class TestTcpForward : public testing::Test
{
  public:
    std::shared_ptr<LoopResourceManager> manager{std::make_shared<LoopResourceManager>()};
    Listener listener;
    std::atomic<int> received{0};
    OnTcpForwardDataReceive onData = [this](const Aws::Crt::ByteBuf &) { received++; };
};

TEST_F(TestTcpForward, ResetWhileConnectingClosesTheSocket)
{
    // Connect and destroy in one go on the loop thread, like OnStreamStart followed at once by OnStreamReset
    for (int i = 0; i < 20; i++)
    {
        OnLoop(manager->loop, [&] {
            auto forward = std::unique_ptr<TcpForward>(new TcpForward(manager, listener.port, onData, "127.0.0.1"));
            forward->Connect();
        });
        ASSERT_TRUE(listener.NextConnectionGetsClosed()) << "attempt " << i;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200)); // any late callback would run now
    ASSERT_EQ(0, received.load());
}

TEST_F(TestTcpForward, ResetAfterConnectingClosesTheSocket)
{
    auto forward = std::unique_ptr<TcpForward>(new TcpForward(manager, listener.port, onData, "127.0.0.1"));
    OnLoop(manager->loop, [&] { forward->Connect(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(200)); // connected
    OnLoop(manager->loop, [&] { forward.reset(); });
    ASSERT_TRUE(listener.NextConnectionGetsClosed());
}

TEST_F(TestTcpForward, DestroyedFromAnotherThreadClosesTheSocket)
{
    // e.g. shutting down: aws_socket_close only works on the socket's loop, so TcpForward closes it there
    auto forward = std::unique_ptr<TcpForward>(new TcpForward(manager, listener.port, onData, "127.0.0.1"));
    OnLoop(manager->loop, [&] { forward->Connect(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    forward.reset(); // on the test thread
    ASSERT_TRUE(listener.NextConnectionGetsClosed());
}

TEST_F(TestTcpForward, DestroyedBeforeConnecting)
{
    auto forward = std::unique_ptr<TcpForward>(new TcpForward(manager, listener.port, onData, "127.0.0.1"));
    forward.reset(); // never connected: no event loop yet, nothing to wait for
    SUCCEED();
}
