find_package(ament_cmake_gmock REQUIRED)
find_package(ament_cmake_gtest REQUIRED)
find_package(launch_testing_ament_cmake REQUIRED)
find_package(rmw_implementation_cmake REQUIRED)
find_package(test_msgs REQUIRED)

ament_add_gmock(test_domain_bridge
  domain_bridge/test_domain_bridge.cpp
)
if(TARGET test_domain_bridge)
  target_link_libraries(test_domain_bridge rclcpp::rclcpp)
  target_link_libraries(test_domain_bridge ${PROJECT_NAME}_lib)
endif()

ament_add_gmock(test_parse_domain_bridge_yaml_config
  domain_bridge/test_parse_domain_bridge_yaml_config.cpp
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/domain_bridge"
)
if(TARGET test_parse_domain_bridge_yaml_config)
  target_link_libraries(test_parse_domain_bridge_yaml_config ${PROJECT_NAME}_lib)
endif()

# The following tests are run for each available RMW implementation
function(add_communication_tests)
  set(rmw_implementation_env RMW_IMPLEMENTATION=${rmw_implementation})
  ament_add_gmock(test_qos_matching${target_suffix}
    domain_bridge/test_qos_matching.cpp
    ENV ${rmw_implementation_env}
  )
  if(TARGET test_qos_matching${target_suffix})
    target_link_libraries(test_qos_matching${target_suffix}
      rclcpp::rclcpp
      ${test_msgs_TARGETS})
    target_link_libraries(test_qos_matching${target_suffix} ${PROJECT_NAME}_lib)
  endif()

  ament_add_gmock(test_domain_bridge_end_to_end${target_suffix}
    domain_bridge/test_domain_bridge_end_to_end.cpp
    ENV ${rmw_implementation_env}
  )
  if(TARGET test_domain_bridge_end_to_end${target_suffix})
    target_link_libraries(test_domain_bridge_end_to_end${target_suffix}
      rclcpp::rclcpp
      ${test_msgs_TARGETS})
    target_link_libraries(test_domain_bridge_end_to_end${target_suffix} ${PROJECT_NAME}_lib)
  endif()

  ament_add_gmock(test_domain_bridge_services${target_suffix}
    domain_bridge/test_domain_bridge_services.cpp
    ENV ${rmw_implementation_env}
  )
  if(TARGET test_domain_bridge_services${target_suffix})
    target_link_libraries(test_domain_bridge_services${target_suffix}
      rclcpp::rclcpp
      ${test_msgs_TARGETS})
    target_link_libraries(test_domain_bridge_services${target_suffix} ${PROJECT_NAME}_lib)
  endif()

  ament_add_gmock(test_wait_for_graph_events${target_suffix}
    domain_bridge/test_wait_for_graph_events.cpp
    ENV ${rmw_implementation_env}
  )
  if(TARGET test_wait_for_graph_events${target_suffix})
    target_include_directories(test_wait_for_graph_events${target_suffix} PRIVATE
      ${PROJECT_SOURCE_DIR}/src/${PROJECT_NAME})
    target_link_libraries(test_wait_for_graph_events${target_suffix}
      rclcpp::rclcpp
      ${test_msgs_TARGETS})
  endif()
endfunction()
call_for_each_rmw_implementation(add_communication_tests)

# Test executable
add_launch_test(
  test_domain_bridge.launch.py
  WORKING_DIRECTORY "$<TARGET_FILE_DIR:${PROJECT_NAME}_exec>"
)
