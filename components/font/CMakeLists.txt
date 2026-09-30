file(GLOB fonts "*.c")

list(APPEND srcs ${fonts})

list(APPEND incs .)

idf_component_register(SRCS "${srcs}" INCLUDE_DIRS "${incs}" REQUIRES lvgl)
