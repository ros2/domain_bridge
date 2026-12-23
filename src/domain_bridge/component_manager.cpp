// Copyright 2021 Open Source Robotics Foundation, Inc.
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

#include "domain_bridge/component_manager.hpp"

#include <future>
#include <memory>
#include <thread>

#include "rclcpp/executors/single_threaded_executor.hpp"

namespace domain_bridge
{

rclcpp::NodeOptions
ComponentManager::create_node_options(const std::shared_ptr<LoadNode::Request> request)
{
  rclcpp::NodeOptions options;

  // TODO(@fujitatomoya): remove this try-catch block after ComponentManager::create_node_options
  // is fixed to avoid throwing exceptions for unknown parameters in the base class.
  //   https://github.com/ros2/rclcpp/pull/2723
  try {
    options = rclcpp_components::ComponentManager::create_node_options(request);
  } catch(...) {
  }

  for (const auto & a : request->extra_arguments) {
    const rclcpp::Parameter extra_argument = rclcpp::Parameter::from_parameter_msg(a);
    if (extra_argument.get_name() == "domain_id") {
      if (extra_argument.get_type() != rclcpp::ParameterType::PARAMETER_INTEGER ||
        extra_argument.get_value<int>() < 0)
      {
        throw rclcpp_components::ComponentManagerException(
                "Extra component argument 'domain_id' must be a positive integer");
      }
      std::size_t domain_id = extra_argument.get_value<std::size_t>();

      auto it = contexts_.find(domain_id);
      if (it == contexts_.end()) {
        // if context does not already exist for given domain id, create one
        auto context = std::make_shared<rclcpp::Context>();
        rclcpp::InitOptions init_options;
        init_options.auto_initialize_logging(false).set_domain_id(domain_id);
        context->init(0, nullptr, init_options);
        auto it_emplaced_pair = contexts_.emplace(domain_id, context);
        it = it_emplaced_pair.first;
      }
      options.context(it->second);
    }
  }

  return options;
}

#if RCLCPP_VERSION_GTE(30, 1, 1)
// A component can create callback groups after loading, so spin the entire
// node in its own context when it cannot join the manager's executor.
class ComponentManager::ComponentExecutor
{
public:
  explicit ComponentExecutor(const rclcpp::node_interfaces::NodeBaseInterface::SharedPtr & node)
  {
    rclcpp::ExecutorOptions options;
    options.context = node->get_context();
    executor_ = std::make_shared<rclcpp::executors::SingleThreadedExecutor>(options);
    executor_->add_node(node);
    thread_ = std::thread(
      [this, stop = stop_.get_future()] {
        executor_->spin_until_future_complete(stop);
      });
  }

  ~ComponentExecutor()
  {
    // The future also covers unload before the thread starts spinning.
    stop_.set_value();
    executor_->cancel();
    thread_.join();
  }

private:
  std::shared_ptr<rclcpp::Executor> executor_;
  std::promise<void> stop_;
  std::thread thread_;
};

ComponentManager::~ComponentManager()
{
  // The base destructor removes all remaining nodes from the manager's executor.
  for (auto & entry : executors_) {
    entry.second.reset();
    node_wrappers_.erase(entry.first);
  }
}

void
ComponentManager::add_node_to_executor(uint64_t node_id)
{
  auto node = node_wrappers_.at(node_id).get_node_base_interface();
  if (node->get_context() == get_node_base_interface()->get_context()) {
    rclcpp_components::ComponentManager::add_node_to_executor(node_id);
  } else {
    executors_.emplace(node_id, std::make_shared<ComponentExecutor>(node));
  }
}

void
ComponentManager::remove_node_from_executor(uint64_t node_id)
{
  if (!executors_.erase(node_id)) {
    rclcpp_components::ComponentManager::remove_node_from_executor(node_id);
  }
}
#endif

}  // namespace domain_bridge
