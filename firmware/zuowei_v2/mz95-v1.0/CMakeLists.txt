# Only mz95-v1.0 uses these board-local Device MCP modules.
file(GLOB BOARD_SOURCES
    "${BOARD_PATH}/*.c" "${BOARD_PATH}/*.cc"
    "${BOARD_PATH}/chat_session/*.cc"
    "${BOARD_PATH}/mcp/*.cc")
list(APPEND SOURCES ${BOARD_SOURCES})
list(APPEND INCLUDE_DIRS "${BOARD_PATH}" "${BOARD_PATH}/chat_session" "${BOARD_PATH}/mcp")
