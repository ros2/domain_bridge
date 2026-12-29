// Copyright 2026, Open Source Robotics Foundation, Inc.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "rclcpp/context.hpp"
#include "rclcpp/node.hpp"
#include "test_msgs/msg/basic_types.hpp"
#include "test_msgs/srv/empty.hpp"

#include "wait_for_graph_events.hpp"

static constexpr std::size_t kDomain1{1u};
static constexpr std::size_t kDomain2{2u};

using namespace std::chrono_literals;

class TestWaitForGraphEvents : public ::testing::Test
{
protected:
  void SetUp() override
  {
    rclcpp::InitOptions context_options;

    context_1_ = std::make_shared<rclcpp::Context>();
    context_options.auto_initialize_logging(false).set_domain_id(kDomain1);
    context_1_->init(0, nullptr, context_options);

    context_2_ = std::make_shared<rclcpp::Context>();
    context_options.auto_initialize_logging(false).set_domain_id(kDomain2);
    context_2_->init(0, nullptr, context_options);

    rclcpp::NodeOptions node_options;

    node_options.context(context_1_);
    node_1_ = std::make_shared<rclcpp::Node>("wge_node_1", node_options);

    node_options.context(context_2_);
    node_2_ = std::make_shared<rclcpp::Node>("wge_node_2", node_options);
  }

  std::shared_ptr<rclcpp::Context> context_1_;
  std::shared_ptr<rclcpp::Context> context_2_;
  std::shared_ptr<rclcpp::Node> node_1_;
  std::shared_ptr<rclcpp::Node> node_2_;
};

TEST_F(TestWaitForGraphEvents, reentrant_pubsub_callback_and_concurrent_registration)
{
  const std::string trigger_topic("/test_wge_reentrant_trigger");
  const std::string nested_topic_1("/test_wge_reentrant_nested_1");
  const std::string nested_topic_2("/test_wge_reentrant_nested_2");

  domain_bridge::WaitForGraphEvents waiter;

  std::promise<void> nested_same_node_promise;
  auto nested_same_node_future = nested_same_node_promise.get_future();
  std::atomic<bool> nested_same_node_set{false};

  std::promise<void> nested_other_node_promise;
  auto nested_other_node_future = nested_other_node_promise.get_future();
  std::atomic<bool> nested_other_node_set{false};

  std::atomic<bool> outer_triggered{false};

  // Register on node_2_ before any subscription exists so the callback runs on the worker thread.
  waiter.register_on_subscription_qos_ready_callback(
    trigger_topic,
    node_2_,
    [&](const domain_bridge::QosMatchInfo &) {
      if (outer_triggered.exchange(true)) {
        return;
      }
      // Re-enter targeting the SAME node (would self-deadlock if t.mutex were held)
      waiter.register_on_publisher_qos_ready_callback(
        nested_topic_2,
        node_2_,
        [&](const domain_bridge::QosMatchInfo &) {
          if (!nested_same_node_set.exchange(true)) {
            nested_same_node_promise.set_value();
          }
        });
      // Re-enter targeting ANOTHER node (mirrors domain_bridge case 3)
      waiter.register_on_publisher_qos_ready_callback(
        nested_topic_1,
        node_1_,
        [&](const domain_bridge::QosMatchInfo &) {
          if (!nested_other_node_set.exchange(true)) {
            nested_other_node_promise.set_value();
          }
        });
    });

  // Concurrently register callbacks from an external thread to exercise mutex_ -> t.mutex order
  std::atomic<bool> stop_registrations{false};
  std::thread concurrent_registrar([&]() {
      int idx = 0;
      while (!stop_registrations.load() && idx < 25) {
        const std::string extra_topic = "/test_wge_concurrent_" + std::to_string(idx++);
        waiter.register_on_publisher_qos_ready_callback(
          extra_topic,
          node_2_,
          [](const domain_bridge::QosMatchInfo &) {});
        waiter.register_on_publisher_qos_ready_callback(
          extra_topic,
          node_1_,
          [](const domain_bridge::QosMatchInfo &) {});
        std::this_thread::sleep_for(2ms);
      }
    });

  auto sub = node_2_->create_subscription<test_msgs::msg::BasicTypes>(
    trigger_topic, 1, [](const test_msgs::msg::BasicTypes &) {});
  auto pub_2 = node_2_->create_publisher<test_msgs::msg::BasicTypes>(nested_topic_2, 1);
  auto pub_1 = node_1_->create_publisher<test_msgs::msg::BasicTypes>(nested_topic_1, 1);

  EXPECT_EQ(nested_same_node_future.wait_for(10s), std::future_status::ready);
  EXPECT_EQ(nested_other_node_future.wait_for(10s), std::future_status::ready);

  stop_registrations.store(true);
  concurrent_registrar.join();
}

TEST_F(TestWaitForGraphEvents, teardown_concurrent_with_reentrant_callback)
{
  for (int iter = 0; iter < 10; ++iter) {
    const std::string trigger_topic = "/test_wge_teardown_trigger_" + std::to_string(iter);
    const std::string nested_topic = "/test_wge_teardown_nested_" + std::to_string(iter);

    auto waiter = std::make_unique<domain_bridge::WaitForGraphEvents>();
    auto * raw_waiter = waiter.get();

    std::promise<void> in_callback_promise;
    auto in_callback_future = in_callback_promise.get_future();
    std::atomic<bool> signaled{false};
    std::atomic<int> callback_executions{0};

    raw_waiter->register_on_subscription_qos_ready_callback(
      trigger_topic,
      node_2_,
      [&, raw_waiter](const domain_bridge::QosMatchInfo &) {
        callback_executions.fetch_add(1);
        if (!signaled.exchange(true)) {
          in_callback_promise.set_value();
        }
        // Delay briefly so destructor races directly with re-entrant registration
        std::this_thread::sleep_for(5ms);
        raw_waiter->register_on_publisher_qos_ready_callback(
          nested_topic,
          node_1_,
          [&](const domain_bridge::QosMatchInfo &) {
            callback_executions.fetch_add(1);
          });
      });

    auto sub = node_2_->create_subscription<test_msgs::msg::BasicTypes>(
      trigger_topic, 1, [](const test_msgs::msg::BasicTypes &) {});

    ASSERT_EQ(in_callback_future.wait_for(10s), std::future_status::ready);

    // Tear down while the worker callback is re-entering register_on_publisher_qos_ready_callback
    waiter.reset();

    const int count_after_destroy = callback_executions.load();
    std::this_thread::sleep_for(30ms);
    EXPECT_EQ(callback_executions.load(), count_after_destroy);
  }
}

TEST_F(TestWaitForGraphEvents, reentrant_server_ready_callback)
{
  const std::string service_name("/test_wge_reentrant_service");
  const std::string nested_topic("/test_wge_service_nested_topic");

  domain_bridge::WaitForGraphEvents waiter;

  std::promise<void> nested_promise;
  auto nested_future = nested_promise.get_future();
  std::atomic<bool> nested_set{false};

  auto client = node_1_->create_client<test_msgs::srv::Empty>(service_name);
  waiter.register_on_server_ready_callback(
    client,
    node_1_,
    [&]() {
      // Re-enter targeting the same node from a service-ready callback
      waiter.register_on_publisher_qos_ready_callback(
        nested_topic,
        node_1_,
        [&](const domain_bridge::QosMatchInfo &) {
          if (!nested_set.exchange(true)) {
            nested_promise.set_value();
          }
        });
    });

  auto srv = node_1_->create_service<test_msgs::srv::Empty>(
    service_name,
    [](
      const std::shared_ptr<test_msgs::srv::Empty::Request>,
      std::shared_ptr<test_msgs::srv::Empty::Response>) {});
  auto pub = node_1_->create_publisher<test_msgs::msg::BasicTypes>(nested_topic, 1);

  EXPECT_EQ(nested_future.wait_for(10s), std::future_status::ready);
}
