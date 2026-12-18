set(SOURCES_LIST
    ${CMAKE_CURRENT_SOURCE_DIR}/bhm_node.c
    ${CMAKE_CURRENT_SOURCE_DIR}/callbacks.c
    ${CMAKE_CURRENT_SOURCE_DIR}/hal_bsp_aht20.c
    ${CMAKE_CURRENT_SOURCE_DIR}/hal_bsp_k230d_uart.c
    ${CMAKE_CURRENT_SOURCE_DIR}/hal_bsp_ssd1306.c
    ${CMAKE_CURRENT_SOURCE_DIR}/hal_bsp_mpu6050.c
    ${CMAKE_CURRENT_SOURCE_DIR}/hal_bsp_vl53l1x.c
)

# 帧协议实现放在网关目录，节点端直接引用同一份，避免两端各存一份 CRC/组帧逻辑后改漏。
# 阈值告警 FSM 同理：两端编同一个 bhm_alarm.c，"节点认为超阈、网关认为没超"
# 这种扯皮从机制上就不可能发生。蜂鸣器驱动同理：同一个脚、同一套 PWM 参数、
# 同一组告警节奏，编同一个 bhm_buzzer.c，现场听起来是一个节奏。
# 若网关样例同时被打开，那边已经编过这两个文件，这里不能再编，否则重复定义。
if(NOT DEFINED CONFIG_SAMPLE_SUPPORT_SLE_BHM_GATEWAY)
    set(SOURCES_LIST ${SOURCES_LIST}
        ${CMAKE_CURRENT_SOURCE_DIR}/../sle_06_bhm_gateway/bhm_protocol.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../sle_06_bhm_gateway/bhm_alarm.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../sle_06_bhm_gateway/bhm_buzzer.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../sle_06_bhm_gateway/bhm_ws2812.c
    )
endif()

set(SOURCES "${SOURCES}" ${SOURCES_LIST} PARENT_SCOPE)
