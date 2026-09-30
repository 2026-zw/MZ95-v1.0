file(GLOB_RECURSE APP_PAGES_SRC "src/**.c")

# 按配置选择 VPG 表情集（只编译选中套，节省 Flash）
if(CONFIG_EMOJI_SET_240)
    file(GLOB APP_PAGES_VPG "assets/images/vpg/set240/*.c")
elseif(CONFIG_EMOJI_SET_160_LXH)
    file(GLOB APP_PAGES_VPG "assets/images/vpg/set160_lxh/*.c")
elseif(CONFIG_EMOJI_SET_160_ZW2)
    if(CONFIG_MZ73_DUAL_LCD_LR_EMOJI)
        # LR 模式：主屏用 left，不编译原始 zw2
        file(GLOB APP_PAGES_VPG "assets/images/vpg/set160_zw2_l/*.c")
    else()
        file(GLOB APP_PAGES_VPG "assets/images/vpg/set160_zw2/*.c")
    endif()
elseif(CONFIG_EMOJI_SET_160_EMO2)
    file(GLOB APP_PAGES_VPG "assets/images/vpg/set160_emo2/*.c")
else()
    set(APP_PAGES_VPG "")
endif()

# 双屏异表情时，副屏需要 LXH 表情集
if(CONFIG_MZ73_DUAL_LCD_DIFF_EMOJI)
    if(NOT CONFIG_EMOJI_SET_160_LXH)
        file(GLOB APP_PAGES_VPG_SEC "assets/images/vpg/set160_lxh/*.c")
        list(APPEND APP_PAGES_VPG ${APP_PAGES_VPG_SEC})
    endif()
endif()

# 双屏左右配对模式：副屏用 right
if(CONFIG_MZ73_DUAL_LCD_LR_EMOJI)
    file(GLOB APP_PAGES_VPG_R "assets/images/vpg/set160_zw2_r/*.c")
    list(APPEND APP_PAGES_VPG ${APP_PAGES_VPG_R})
endif()

# 其他 assets (fonts, emoji PNGs, 天气图标, qrcode 等)
file(GLOB APP_PAGES_IMAGES "assets/images/*.c")

# AP 配网页二维码：只有打开的板子才编译它
# （未被引用的 const 资源实测也会进 flash，所以这里用配置门控，而不是靠 gc-sections）
if(CONFIG_WIFI_CONFIG_SHOW_QRCODE)
    list(APPEND APP_PAGES_IMAGES "${CMAKE_CURRENT_SOURCE_DIR}/assets/images/qrcode/ap_config_qrcode.c")
endif()
file(GLOB_RECURSE APP_PAGES_FONTS "assets/fonts/*.c")
file(GLOB_RECURSE APP_PAGES_EMOJI "assets/images/emoji/*.c")
set(APP_PAGES_OTHER ${APP_PAGES_IMAGES} ${APP_PAGES_FONTS} ${APP_PAGES_EMOJI})

idf_component_register(
    SRCS ${APP_PAGES_VPG} ${APP_PAGES_OTHER} ${APP_PAGES_SRC}
    INCLUDE_DIRS "include"
    REQUIRES lvgl page_manager
)
