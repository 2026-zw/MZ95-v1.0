#include "mz73-s3-sm.h"
#include "config.h"
#include "device_state.h"
#include "display.h"
#include "display/lv_display.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_lcd_gc9a01.h"
#include "esp_lcd_gc9d01.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_st7735p3.h"
#include "esp_lv_adapter_input.h"
#include "hal/gpio_types.h"
#include "hal/lcd_types.h"
#include "misc/lv_color.h"
#include "mz_touch.h"
#include "pm_board_display.hpp"
#include "widgets/label/lv_label.h"
#include "mcp_servo_controller.hpp"
#include "lcd_cmd.h"
#include <cstdio>
#include <string_view>

#define TAG "ZwMz01C3Lcd"

/* ── 齿轮马达驱动：GPIO14/15 软件模拟 PWM ──
 *
 * GPIO14(MOTO2_A) 和 GPIO15(MOTO2_B) 直驱齿轮马达（无H桥驱动板）。
 * 用 FreeRTOS 任务做软件 PWM，正反转速度完全对称。
 *
 * 正转：A相 soft-PWM(speed%) + B相低    → 电流 A→B
 * 反转：A相低                + B相 soft-PWM(speed%) → 电流 B→A
 * 停止：A相低                + B相低
 *
 * 软件PWM周期 20ms（50Hz），占空比由 gear_speed(0~100) 控制。
 * 每个周期内高电平时间 = speed% × 20ms，低电平时间 = (100-speed)% × 20ms。
 */
#define GEAR_SOFT_PWM_PERIOD_MS   20     // PWM 周期 20ms = 50Hz

static volatile int gear_state = 0;       // 0=停止 1=正转 2=反转
static volatile int gear_speed = 40;      // 速度 0~100（占空比百分比）
static volatile int gear_fwd_ms = 120;    // 正转持续时间(ms)
static volatile int gear_rev_ms = 120;    // 反转持续时间(ms)
static TaskHandle_t gear_osc_task = NULL;
static TaskHandle_t gear_pwm_task = NULL;

// 软件PWM任务：持续输出PWM波形，根据 gear_state 决定哪个引脚输出
static void GearPwmTaskFunc(void* arg) {
  while (1) {
    int speed = gear_speed;
    int state = gear_state;

    if (state == 0) {
      // 停止：两相都低
      gpio_set_level(MOTO2_A, 0);
      gpio_set_level(MOTO2_B, 0);
      vTaskDelay(pdMS_TO_TICKS(GEAR_SOFT_PWM_PERIOD_MS));
      continue;
    }

    int high_ms = (speed * GEAR_SOFT_PWM_PERIOD_MS) / 100;
    int low_ms = GEAR_SOFT_PWM_PERIOD_MS - high_ms;
    if (high_ms < 1 && speed > 0) high_ms = 1;  // 最低1ms高电平
    if (low_ms < 1) low_ms = 1;                  // 最低1ms低电平

    gpio_num_t active_pin = (state == 2) ? MOTO2_B : MOTO2_A;  // 反转=B, 正转/振荡正转=A
    gpio_num_t idle_pin   = (state == 2) ? MOTO2_A : MOTO2_B;

    // 高电平段
    gpio_set_level(active_pin, 1);
    gpio_set_level(idle_pin, 0);
    if (high_ms > 0) vTaskDelay(pdMS_TO_TICKS(high_ms));

    // 低电平段
    gpio_set_level(active_pin, 0);
    if (low_ms > 0) vTaskDelay(pdMS_TO_TICKS(low_ms));
  }
}

// 设置马达状态（线程安全，由振荡任务调用）
static void gear_motor_forward(void) {
  gear_state = 1;
}

static void gear_motor_reverse(void) {
  gear_state = 2;
}

static void gear_motor_brake(void) {
  gear_state = 0;
}
/* ── 齿轮马达驱动结束 ── */

class ZwMz01C3Lcd : public Mz01C3Lcd {
public:
  ZwMz01C3Lcd() {}
  ~ZwMz01C3Lcd() {}
};

DECLARE_BOARD(ZwMz01C3Lcd);

// Mz01C3Lcd implementation

#if defined(CONFIG_USE_DEVICE_AEC)
void Mz01C3Lcd::ToggleRealtimeChatMode() {
  auto &app = Application::GetInstance();
  app.SetAecMode((app.GetAecMode() == kAecOff) ? kAecOnDeviceSide : kAecOff);
  Settings settings("realtime", true);
  settings.SetInt("enable", (app.GetAecMode() == kAecOff) ? 0 : 1);
  ESP_LOGI(TAG, "set realtime enable: %d",
           (app.GetAecMode() == kAecOff) ? 0 : 1);
  app.Schedule([]() {
    auto &app = Application::GetInstance();
    // app.Close();
    app.Schedule([]() {
      auto &app = Application::GetInstance();
      if (app.GetDeviceState() == kDeviceStateIdle) {
        if (app.GetAecMode() == kAecOff) {
          // display->ShowNotification(Lang::Strings::WAKEUP_WORD_ABORT,
          // 1000);
          Application::GetInstance().PlaySound(Lang::Sounds::OGG_WAKEWORD);
        } else {
          // display->ShowNotification(Lang::Strings::REALTIME_ABORT, 1000);
          Application::GetInstance().PlaySound(Lang::Sounds::OGG_REALTIME);
        }
      } else {
        app.Schedule([]() {
          auto &app = Application::GetInstance();
          if (app.GetAecMode() == kAecOff) {
            // display->ShowNotification(Lang::Strings::WAKEUP_WORD_ABORT,
            // 1000);
            Application::GetInstance().PlaySound(Lang::Sounds::OGG_WAKEWORD);
          } else {
            // display->ShowNotification(Lang::Strings::REALTIME_ABORT, 1000);
            Application::GetInstance().PlaySound(Lang::Sounds::OGG_REALTIME);
          }
        });
      }
    });
  });
}
#endif

void Mz01C3Lcd::ForceIdle() {
  auto state = Application::GetInstance().GetDeviceState();
  if (state == kDeviceStateListening) {
    Application::GetInstance().ToggleChatState();
  } else if (state == kDeviceStateSpeaking) {
    Application::GetInstance().AbortSpeaking(kAbortReasonNone);
    Application::GetInstance().Close();
    // Application::GetInstance().SetDeviceState(kDeviceStateIdle);
  }
  // auto state = Application::GetInstance().GetDeviceState();
  // if (state == kDeviceStateListening) {
  //   Application::GetInstance().ToggleChatState();
  // } else if (state == kDeviceStateSpeaking) {
  //   Application::GetInstance().SetDeviceState(kDeviceStateIdle);
  //   Application::GetInstance().Schedule(
  //       []() { Application::GetInstance().AbortSpeaking(kAbortReasonNone);
  //       });
  //   Application::GetInstance().Close();
  // }
}

void Mz01C3Lcd::InitializeButtons() {
  if (boot_button_) {
    boot_button_->OnClick([this]() {
      auto &app = Application::GetInstance();

      if (McpAlarm::GetInstance()->IsAlarm()) {
        McpAlarm::GetInstance()->StopAlarm();
      }

      if (app.GetDeviceState() == kDeviceStateWifiConfiguring &&
          !SsidManager::GetInstance().GetSsidList().empty()) {
        app.Reboot();
      }
      app.ToggleChatState();
    });
    boot_button_->OnPressRepeaDone([this](uint16_t count) {
      if (count == 1) {
        return;
      }

      // 开机 10 秒内连按 4 次：切换网络模式（必须先于 count >= 3 的 ResetWifi 判断）
      if (count == 4 && esp_timer_get_time() < 10 * 1000 * 1000) {
        ESP_LOGI(TAG, "Switch network type");
        auto display = GetDisplay();
        if (display) {
          display->ShowNotification(
              GetNetworkType() == NetworkType::WIFI ? "切换到 4G 网络" : "切换到 WiFi 网络");
        }
        SwitchNetworkType();
        return;
      }

      // if (audio_codec_->InOtaMode(1) == true) {
      //     ESP_LOGI(TAG, "OTA mode, do not enter chat");
      //     return;
      // }

      // #if defined(CONFIG_VB6824_OTA_SUPPORT) && CONFIG_VB6824_OTA_SUPPORT
      // == 1
      //             if(count >= 7){
      //                 if(GetBoardCfg()->GetFunEnable(kFunEnableVb6824OTA)){
      //                     int ret = audio_codec_->OtaStart(0);
      //                     if(ret == vbAudioCodec::OTA_ERR_NOT_SUPPORT){
      //                         ESP_LOGW(TAG, "Please enable
      //                         VB6824_OTA_SUPPORT");
      //                     }
      //                 }
      //             }else
      // #endif

#ifdef CONFIG_USE_CUSTOM_OTA
      if (count >= 5) {
        if (kDeviceStateUpgrading !=
            Application::GetInstance().GetDeviceState()) {
          auto &app = Application::GetInstance();
          app.StartCheckNewVersionForCustom();
        }

      } else
#endif
          if (count >= 3) {
        if (GetNetworkType() == NetworkType::WIFI) {
          static_cast<WifiBoard&>(GetCurrentBoard()).ResetWifiConfiguration();
        }
      }
    });
  }
}

void Mz01C3Lcd::InitializeSpi() {
  spi_bus_config_t buscfg = {};
  buscfg.mosi_io_num = LCD_SDA_GPIO;
  buscfg.miso_io_num = GPIO_NUM_NC;
  buscfg.sclk_io_num = LCD_CLK_GPIO;
  buscfg.quadwp_io_num = GPIO_NUM_NC;
  buscfg.quadhd_io_num = GPIO_NUM_NC;
  buscfg.max_transfer_sz = 0;
  buscfg.flags = SPICOMMON_BUSFLAG_SLAVE;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

#ifdef CONFIG_MZ73_DUAL_LCD
  // 初始化第二路 SPI 总线（SPI3_HOST），复用摄像头引脚
  spi_bus_config_t buscfg2 = {};
  buscfg2.mosi_io_num = SPI_LCD_GPIO_MOSI_2;
  buscfg2.miso_io_num = SPI_LCD_GPIO_MISO_2;
  buscfg2.sclk_io_num = SPI_LCD_GPIO_SCLK_2;
  buscfg2.quadwp_io_num = GPIO_NUM_NC;
  buscfg2.quadhd_io_num = GPIO_NUM_NC;
  buscfg2.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
  ESP_ERROR_CHECK(spi_bus_initialize(SPI_LCD_HOST_2, &buscfg2, SPI_DMA_CH_AUTO));
  ESP_LOGI(TAG, "SPI3_HOST initialized for secondary LCD");
#endif
}

void Mz01C3Lcd::InitializeLcdDisplay() {
  esp_lcd_panel_io_handle_t panel_io = nullptr;
  esp_lcd_panel_handle_t panel = nullptr;
  esp_lcd_panel_io_spi_config_t io_config = {};

  io_config.cs_gpio_num = LCD_CS_GPIO;
  io_config.dc_gpio_num = LCD_DC_GPIO;
  io_config.spi_mode = 3;   // TEST: some ST7735 clones need mode 3 (CPOL=1, CPHA=1)
  io_config.pclk_hz = 20 * 1000 * 1000;
  io_config.trans_queue_depth = 4;
  io_config.lcd_cmd_bits = 8;
  io_config.lcd_param_bits = 8;

  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_config, &panel_io));

  esp_lcd_panel_dev_config_t panel_config = {};
  panel_config.reset_gpio_num = LCD_RESET_GPIO;
  panel_config.rgb_ele_order = DISPLAY_RGB_ORDER;
  panel_config.data_endian = LCD_RGB_DATA_ENDIAN_BIG;
  panel_config.bits_per_pixel = 16;

#ifdef CONFIG_MZ73_LCD_ST7735P3_128X128
  // ST7735P3 128x128 LCD - dedicated driver with full custom init commands.
  // The dedicated driver (not ST7789) is required: ST7789's init sends
  // RAMCTRL (0xB0) and uses COLMOD 0x55, both incompatible with ST7735
  // (no RAMCTRL; COLMOD is 0x05), causing diagonal image wrapping + snow.
  st7735p3_vendor_config_t st7735p3_vendor_config = {
      .init_cmds = st7735p3_vendor_init_cmds,
      .init_cmds_size = ST7735P3_VENDOR_INIT_CMDS_SIZE,
  };
  panel_config.vendor_config = &st7735p3_vendor_config;
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7735p3(panel_io, &panel_config, &panel));
#elif defined(CONFIG_MZ73_LCD_ST7796_240X240)
  // ST7796 240x240 LCD with custom init commands
  st7796_vendor_config_t st7796_vendor_config = {
      .init_cmds = st7796_vendor_init_cmds,
      .init_cmds_size = ST7796_VENDOR_INIT_CMDS_SIZE,
  };
  panel_config.vendor_config = &st7796_vendor_config;
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7796(panel_io, &panel_config, &panel));
#else
  // GC9D01 LCD (160x160 or 240x240)
  ESP_ERROR_CHECK(esp_lcd_new_panel_gc9d01(panel_io, &panel_config, &panel));
#endif

  esp_lcd_panel_reset(panel);
  esp_lcd_panel_init(panel);

  // ST7735P3 init_cmds include MADCTL/COLMOD/DISPON but NOT inversion;
  // enable inversion here (DISPLAY_INVERT_COLOR=true for Truly 0.85").
  // mirror/swap_xy are idempotent on the init_cmds MADCTL (0xC8).
  esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
  esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
  esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);
  // esp_lcd_panel_set_gap(panel, 24, 0);//横屏需要设置x方向偏移24

#ifdef CONFIG_MZ73_LCD_ST7735P3_128X128
  // === DIAGNOSTIC (temporary): border+cross+corners pattern to see how the
  // 128x128 buffer maps to the panel. Bypasses LVGL (direct draw_bitmap).
  // Pattern is white/black (byte-swap invariant). Inversion is disabled below
  // so white=black, black=white (panel needs inversion for correct color).
  // Hold ~10s. Report/photograph: is the border a clean rectangle at the screen
  // edge? tilted? are 4 corners at the 4 screen corners? cross centered? snow?
  {
      // Enable backlight now (InitializeBacklight runs later, after this function,
      // so without this the diagnostic would be invisible on a dark panel).
      gpio_config_t bl_cfg = {};
      bl_cfg.pin_bit_mask = (1ULL << LCD_BL_GPIO);
      bl_cfg.mode = GPIO_MODE_OUTPUT;
      gpio_config(&bl_cfg);
      gpio_set_level(LCD_BL_GPIO, 1);
      // Temporarily disable inversion so white=white, black=black (clearer to read).
      esp_lcd_panel_invert_color(panel, false);

      size_t sz = (size_t)DISPLAY_WIDTH * DISPLAY_HEIGHT * 2;
      uint16_t *pat = (uint16_t *)calloc(1, sz);
      if (pat) {
          // Single diagnostic pattern: black background + white border (2px) +
          // white cross (center 4px) + 4 white corner squares (14x14).
          // With inversion off (set above), white renders BLACK and black renders WHITE,
          // so you should see: WHITE screen + BLACK border + BLACK cross + BLACK corners.
          // This reveals exactly how the 128x128 buffer maps to the panel:
          //   - border at screen edge & a clean rectangle? -> offset/coverage correct
          //   - border tilted/sheared?                     -> GRAM row shear (addressing)
          //   - 4 corners at the screen's 4 corners?       -> mapping/orientation
          //   - cross centered?                            -> centering
          //   - snow region?                               -> unwritten GRAM (coverage gap)
          for (int y = 0; y < DISPLAY_HEIGHT; y++) {
              for (int x = 0; x < DISPLAY_WIDTH; x++) {
                  bool border = (x < 2 || x > 125 || y < 2 || y > 157);
                  bool cross = (x >= 62 && x <= 65) || (y >= 78 && y <= 81);
                  bool corner = (x < 14 && y < 14) || (x > 113 && y < 14) ||
                                (x < 14 && y > 145) || (x > 113 && y > 145);
                  pat[y * DISPLAY_WIDTH + x] = (border || cross || corner) ? 0xFFFF : 0x0000;
              }
          }
          esp_lcd_panel_draw_bitmap(panel, DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y,
                                    DISPLAY_OFFSET_X + DISPLAY_WIDTH,
                                    DISPLAY_OFFSET_Y + DISPLAY_HEIGHT, pat);
          ESP_LOGI(TAG, "ST7735P3 DIAG: border+cross+corners, hold 10s");
          vTaskDelay(pdMS_TO_TICKS(10000));
          free(pat);
      }
      // Restore inversion for normal operation
      esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
  }
#endif

#ifdef CONFIG_MZ73_DUAL_LCD
  // 初始化第二块 LCD（同型号 GC9D01，挂在 SPI3_HOST 上）
  ESP_LOGI(TAG, "Initializing secondary LCD on SPI3_HOST");

  esp_lcd_panel_io_spi_config_t io_config2 = {};
  io_config2.cs_gpio_num = SPI_LCD_GPIO_CS_2;
  io_config2.dc_gpio_num = SPI_LCD_GPIO_DC_2;
  io_config2.spi_mode = 0;
  io_config2.pclk_hz = 20 * 1000 * 1000;
  io_config2.trans_queue_depth = 4;
  io_config2.lcd_cmd_bits = 8;
  io_config2.lcd_param_bits = 8;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI_LCD_HOST_2, &io_config2, &panel_io_2_));

  esp_lcd_panel_dev_config_t panel_config2 = {};
  panel_config2.reset_gpio_num = SPI_LCD_GPIO_RST_2;
  panel_config2.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  panel_config2.data_endian = LCD_RGB_DATA_ENDIAN_BIG;
  panel_config2.bits_per_pixel = 16;
  ESP_ERROR_CHECK(esp_lcd_new_panel_gc9d01(panel_io_2_, &panel_config2, &panel_2_));

  esp_lcd_panel_reset(panel_2_);
  esp_lcd_panel_init(panel_2_);
  esp_lcd_panel_invert_color(panel_2_, DISPLAY_INVERT_COLOR);
  esp_lcd_panel_mirror(panel_2_, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

  // 第二块屏背光
  if (SPI_LCD_BL_2 != GPIO_NUM_NC) {
    gpio_config_t bl_cfg = {};
    bl_cfg.pin_bit_mask = 1ULL << SPI_LCD_BL_2;
    bl_cfg.mode = GPIO_MODE_OUTPUT;
    gpio_config(&bl_cfg);
    gpio_set_level(SPI_LCD_BL_2, 1);
  }

  ESP_LOGI(TAG, "Secondary LCD initialized: io=%p panel=%p", panel_io_2_, panel_2_);
#endif

  int angle = 0;
  AngleMap angle_map_ = {(angle) % 360, (angle + 90) % 360, (angle + 180) % 360,
                         (angle + 270) % 360};

  display_ =
      new PmBoardDisplay(panel_io, panel, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                         DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X,
                         DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY, angle_map_
#ifdef CONFIG_MZ73_DUAL_LCD
                         , panel_io_2_, panel_2_
#endif
                         );
}

void Mz01C3Lcd::InitializeBacklight() {
  xTaskCreate(
      [](void *arg) {
        vTaskDelay(pdMS_TO_TICKS(300));
        auto backlight_ = (Backlight **)arg;
        gpio_set_pull_mode(LCD_BL_GPIO, GPIO_PULLUP_PULLDOWN);
        *backlight_ =
            new PwmBacklight(LCD_BL_GPIO, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        (*backlight_)->RestoreBrightness();
        vTaskDelete(NULL);
      },
      "backlight_init", 1024 * 2, &backlight_, 1, NULL);
}

QueueHandle_t Mz01C3Lcd::servo_queue_ = nullptr;
QueueHandle_t Mz01C3Lcd_servo_queue_ = nullptr;

/* 头部舵机动作结构 */
typedef struct {
    char emotion[32];
} head_servo_cmd_t;

/* 头部舵机动作队列 */
static QueueHandle_t head_servo_queue_ = nullptr;

/* 头部舵机动作任务 */
static void HeadServoTaskFunc(void *arg) {
    (void)arg;
    head_servo_cmd_t cmd;

    for (;;) {
        if (xQueueReceive(head_servo_queue_, &cmd, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        mz_servo_handle_t h = mz_servo_get_handle(2);  // 头部舵机
        if (!h) {
            ESP_LOGW(TAG, "Head servo not available");
            continue;
        }

        const char* emotion = cmd.emotion;
        ESP_LOGI(TAG, "Head servo emotion: %s", emotion);

        /* 根据表情执行头部舵机动作 */
        if (strcmp(emotion, "neutral") == 0 || strcmp(emotion, "idle") == 0) {
            mz_servo_set_angle(h, 90.0f);
        }
        else if (strcmp(emotion, "happy") == 0 || strcmp(emotion, "laughing") == 0 ||
                 strcmp(emotion, "loving") == 0 || strcmp(emotion, "surprised") == 0 ||
                 strcmp(emotion, "shocked") == 0 || strcmp(emotion, "winking") == 0 ||
                 strcmp(emotion, "funny") == 0 || strcmp(emotion, "delicious") == 0 ||
                 strcmp(emotion, "kissy") == 0 || strcmp(emotion, "silly") == 0 ||
                 strcmp(emotion, "excited") == 0 || strcmp(emotion, "proud") == 0) {
            mz_servo_set_angle(h, 30.0f);
            vTaskDelay(pdMS_TO_TICKS(400));
            mz_servo_set_angle(h, 60.0f);
            vTaskDelay(pdMS_TO_TICKS(400));
            mz_servo_set_angle(h, 150.0f);
            vTaskDelay(pdMS_TO_TICKS(600));
            mz_servo_set_angle(h, 90.0f);
        }
        else if (strcmp(emotion, "sad") == 0 || strcmp(emotion, "crying") == 0) {
            mz_servo_set_angle(h, 45.0f);
            vTaskDelay(pdMS_TO_TICKS(800));
            mz_servo_set_angle(h, 15.0f);
            vTaskDelay(pdMS_TO_TICKS(800));
            mz_servo_set_angle(h, 0.0f);
            vTaskDelay(pdMS_TO_TICKS(1000));
            mz_servo_set_angle(h, 90.0f);
        }
        else if (strcmp(emotion, "angry") == 0 || strcmp(emotion, "disgusted") == 0 ||
                 strcmp(emotion, "frustrated") == 0 || strcmp(emotion, "annoyed") == 0) {
            mz_servo_set_angle(h, 180.0f);
            vTaskDelay(pdMS_TO_TICKS(250));
            mz_servo_set_angle(h, 100.0f);
            vTaskDelay(pdMS_TO_TICKS(250));
            mz_servo_set_angle(h, 170.0f);
            vTaskDelay(pdMS_TO_TICKS(600));
            mz_servo_set_angle(h, 90.0f);
        }
        else if (strcmp(emotion, "thinking") == 0 || strcmp(emotion, "confused") == 0 ||
                 strcmp(emotion, "nervous") == 0 || strcmp(emotion, "worried") == 0) {
            mz_servo_set_angle(h, 40.0f);
            vTaskDelay(pdMS_TO_TICKS(500));
            mz_servo_set_angle(h, 140.0f);
            vTaskDelay(pdMS_TO_TICKS(500));
            mz_servo_set_angle(h, 120.0f);
            vTaskDelay(pdMS_TO_TICKS(500));
            mz_servo_set_angle(h, 160.0f);
            vTaskDelay(pdMS_TO_TICKS(600));
            mz_servo_set_angle(h, 90.0f);
        }
        else {
            mz_servo_set_angle(h, 90.0f);
        }

        ESP_LOGI(TAG, "Head servo action done: %s", emotion);
    }
}

/* 发送头部舵机表情命令 */
void send_head_servo_emotion(const char* emotion) {
    if (!emotion || !head_servo_queue_) return;
    head_servo_cmd_t cmd;
    snprintf(cmd.emotion, sizeof(cmd.emotion), "%s", emotion);
    xQueueSend(head_servo_queue_, &cmd, 0);
}

void Mz01C3Lcd::ServoTaskFunc(void *arg) {
  (void)arg;
  int msg;
  for (;;) {
    if (xQueueReceive(servo_queue_, &msg, portMAX_DELAY) != pdTRUE) {
      continue;
    }
    if (msg < 0 || msg > 2) continue;
    mz_servo_handle_t h = mz_servo_get_handle(msg);
    if (!h) continue;
    mz_servo_set_angle(h, 45.0f);
    vTaskDelay(pdMS_TO_TICKS(400));
    mz_servo_set_angle(h, 135.0f);
    vTaskDelay(pdMS_TO_TICKS(400));
    mz_servo_set_angle(h, 90.0f);
    ESP_LOGI(TAG, "servo %d swing done", msg);
  }
}

void Mz01C3Lcd::InitializeServos() {
  mz_servo_config_t configs[] = {
      {M_DAT1, 0, 180.0f, 500.0f, 2500.0f},      // 舵机0: 左手 GPIO12
      {M_DAT2, 0, 180.0f, 500.0f, 2500.0f},      // 舵机1: 右手 GPIO13
  };
  esp_err_t ret = mz_servo_init(configs, 2, 50);
  if (ret != ESP_OK) {
    ESP_LOGE(TAG, "servo init failed: %s", esp_err_to_name(ret));
    return;
  }

  vTaskDelay(pdMS_TO_TICKS(100));
  for (int i = 0; i < 2; i++) {
    mz_servo_set_angle(mz_servo_get_handle(i), 90.0f);
  }

  servo_queue_ = xQueueCreate(4, sizeof(int));
  Mz01C3Lcd_servo_queue_ = servo_queue_;
  xTaskCreate(ServoTaskFunc, "servo_act", 4096, NULL, 5, NULL);

  /* 初始化头部舵机表情任务 */
  head_servo_queue_ = xQueueCreate(4, sizeof(head_servo_cmd_t));
  xTaskCreate(HeadServoTaskFunc, "head_servo", 4096, NULL, 5, NULL);

  ESP_LOGI(TAG, "servos initialized (MCPWM 4ch @ 50Hz, centered)");
}

void Mz01C3Lcd::InitializeMotors() {
  // GPIO11 = MOTO1_EN -> 震动马达（普通GPIO高低电平控制）
  // GPIO14 = MOTO2_A  -> 齿轮马达 A相（软件PWM）
  // GPIO15 = MOTO2_B  -> 齿轮马达 B相（软件PWM）

  gpio_config_t io_conf = {};
  io_conf.intr_type = GPIO_INTR_DISABLE;
  io_conf.mode = GPIO_MODE_OUTPUT;
  io_conf.pull_down_en = GPIO_PULLDOWN_ENABLE;  // 下拉，确保上电为低
  io_conf.pull_up_en = GPIO_PULLUP_DISABLE;

  // 震动马达
  io_conf.pin_bit_mask = (1ULL << MOTO1_EN);
  gpio_config(&io_conf);
  gpio_set_level(MOTO1_EN, 0);

  // 齿轮马达 A/B 相：普通 GPIO 输出，由软件 PWM 任务控制
  io_conf.pin_bit_mask = (1ULL << MOTO2_A) | (1ULL << MOTO2_B);
  gpio_config(&io_conf);
  gpio_set_level(MOTO2_A, 0);
  gpio_set_level(MOTO2_B, 0);

  ESP_LOGI(TAG, "motors init: vibrate(GPIO%d) gear(A=GPIO%d B=GPIO%d)...",
           MOTO1_EN, MOTO2_A, MOTO2_B);

  // 上电自检：震动马达短抖 200ms
  gpio_set_level(MOTO1_EN, 1);
  vTaskDelay(pdMS_TO_TICKS(200));
  gpio_set_level(MOTO1_EN, 0);

  // 启动齿轮马达软件PWM任务
  xTaskCreate(GearPwmTaskFunc, "gear_pwm", 4096, NULL, 3, &gear_pwm_task);

  ESP_LOGI(TAG, "motors init done (gear: soft-PWM @%dms period, A=GPIO%d B=GPIO%d)",
           GEAR_SOFT_PWM_PERIOD_MS, MOTO2_A, MOTO2_B);
}

Mz01C3Lcd::Mz01C3Lcd()
    : DualNetworkBoard(TX_4G_GPIO, RX_4G_GPIO, GPIO_NUM_NC, /*default_net_type=*/1) {
  if (BOOT_BUTTON_GPIO != -1) {
    boot_button_ = new Button(BOOT_BUTTON_GPIO, false, 3000);
  }
  gpio_set_pull_mode(MCU_SLEEP_GPIO, GPIO_PULLUP_ONLY);
  gpio_set_level(MCU_SLEEP_GPIO, 1);
  gpio_set_direction(MCU_SLEEP_GPIO, GPIO_MODE_OUTPUT);

  audio_codec_ = new VbAduioCodec(CODEC_TX_GPIO, CODEC_RX_GPIO);

  InitializeSpi();
  InitializeLcdDisplay();
  InitializeBacklight();

#if defined(CONFIG_USE_DEVICE_AEC)
  Settings settings("realtime", false);
#ifdef CONFIG_DEVICE_AEC_DEFAULT_OFF
  bool realtime_chat_enabled = settings.GetInt("enable", false);
#else
  bool realtime_chat_enabled = settings.GetInt("enable", true);
#endif
  auto &app = Application::GetInstance();
  if (realtime_chat_enabled) {
    app.SetAecMode(kAecOnDeviceSide, false);
  } else {
    app.SetAecMode(kAecOff, false);
  }
// #else
//     if (GetBoardCfg()->GetFunEnable(kFunEnableDeviceAce)) {
//       ESP_LOGW(TAG, "CONFIG_USE_DEVICE_AEC not enable");
//     }
#endif

  McpAlarm::GetInstance()->Init();
  McpAlarm::GetInstance()->SetOnAlarmCallback(
      [this](int time, const std::string &name) {
        std::string text;
        if (name == "") {
          text = "闹钟提醒";
        } else {
          char buf[128];
          snprintf(buf, sizeof(buf), "闹钟提醒：%s", name.c_str());
          text = buf;
        }
        is_alarm_ringing_ = true;
        Application::GetInstance().Schedule([this, text]() {
          ((PmBoardDisplay *)display_)->StopIdleTimer();
          if (this->display_ != nullptr) {
            DisplayLockGuard lock(this->display_);
            app_toast_show(text.c_str(), 60000);
          }
        });
      });
  McpAlarm::GetInstance()->SetOnAlarmStopCallback([this]() {
    is_alarm_ringing_ = false;
    Application::GetInstance().Schedule([this]() {
      if (Application::GetInstance().GetDeviceState() == kDeviceStateIdle) {
        ((PmBoardDisplay *)display_)->StartIdleTimer();
      }
      if (this->display_ != nullptr) {
        DisplayLockGuard lock(this->display_);
        app_toast_cancel_all();
      }
    });
  });
  McpOtaChecker::GetInstance()->Init();
  McpAecController::GetInstance().Init();

  InitializeButtons();
  InitializeMotors();   // GPIO14/15 齿轮马达（软件PWM）
  InitializeServos();   // GPIO12/13 舵机
  McpServoController::GetInstance().Init();

  mz_touch_init(TOUCH_TX, [](uint8_t key_state) {
    static uint8_t last_pressed = 0;

    if (key_state != 0 && last_pressed == 0) {
      if (key_state & 0x01) {
        // 左手触摸 → 齿轮马达：按一下启动正反转振荡，再按一下停止
        if (gear_state == 0) {
          gear_state = 1;  // 立即启动正转，PWM任务开始输出
          ESP_LOGI(TAG, "touch key0 -> gear motor OSCILLATE start (speed=%d%%)", gear_speed);
          xTaskCreate([](void* arg) {
            while (1) {
              // forward: PWM task reads gear_state=1 -> A pin PWM
              gear_state = 1;
              vTaskDelay(pdMS_TO_TICKS(gear_fwd_ms));
              if (gear_state != 1) break;

              // reverse: PWM task reads gear_state=2 -> B pin PWM
              gear_state = 2;
              vTaskDelay(pdMS_TO_TICKS(gear_rev_ms));
              if (gear_state != 2) break;
            }
            gear_motor_brake();
            gear_osc_task = NULL;
            ESP_LOGI(TAG, "gear motor: oscillate stopped");
            vTaskDelete(NULL);
          }, "gear_osc", 4096, NULL, 2, &gear_osc_task);
        } else {
          // 停止振荡
          ESP_LOGI(TAG, "touch key0 -> gear motor STOP");
          gear_state = 0;
        }
      } else if (key_state & 0x02) {
        // 右手触摸 → 右手舵机摆动
        int servo_idx = 1;
        if (Mz01C3Lcd::servo_queue_) {
          xQueueSend(Mz01C3Lcd::servo_queue_, &servo_idx, 0);
        }
        ESP_LOGI(TAG, "touch key1 -> servo %d", servo_idx);
      } else if (key_state & 0x04) {
        // 第三触摸 → 左手舵机摆动
        int servo_idx = 0;
        if (Mz01C3Lcd::servo_queue_) {
          xQueueSend(Mz01C3Lcd::servo_queue_, &servo_idx, 0);
        }
        ESP_LOGI(TAG, "touch key2 -> servo %d", servo_idx);
      }

#ifdef CONFIG_MZ73_DUAL_LCD_LR_EMOJI
      // 右手触摸 → lighting 表情 + ha.ogg，播完后恢复默认
      if (key_state & 0x02) {
        Application::GetInstance().Schedule([]() {
          auto display = Board::GetInstance().GetDisplay();
          if (display) display->SetEmotion("lighting");
          extern const char ha_ogg_start[] asm("_binary_ha_ogg_start");
          extern const char ha_ogg_end[] asm("_binary_ha_ogg_end");
          std::string_view ha_sv(ha_ogg_start, ha_ogg_end - ha_ogg_start);
          Application::GetInstance().PlaySound(ha_sv);
        });
        // lighting 播放约1.2秒后恢复默认表情
        // 用 FreeRTOS 延时 + Schedule 投递，不占主线程
        xTaskCreate([](void* arg) {
          vTaskDelay(pdMS_TO_TICKS(1200));
          Application::GetInstance().Schedule([]() {
            auto display = Board::GetInstance().GetDisplay();
            if (display) display->SetEmotion("neutral");
          });
          vTaskDelete(NULL);
        }, "lighting_rst", 2048, NULL, 2, NULL);
      }
#endif
    }

    last_pressed = key_state;
  });

  audio_codec_->OnWakeUp([this](std::string command) {
    ESP_LOGI(TAG, "command: %s, wake word: %s", command.c_str(),
             vb6824_get_wakeup_word());
    if (command == std::string(vb6824_get_wakeup_word())) {
      ESP_LOGI(TAG, "wake word detected");
      auto state = Application::GetInstance().GetDeviceState();
      if (state == kDeviceStateUnknown || state == kDeviceStateStarting ||
          state == kDeviceStateWifiConfiguring) {
        Application::GetInstance().PlaySound(Lang::Sounds::OGG_NET_DISCONNECT);
      } else if (state == kDeviceStateIdle || state == kDeviceStateListening ||
                 state == kDeviceStateSpeaking) {
#ifdef CONFIG_LANGUAGE_ZH_CN
        Application::GetInstance().WakeWordInvoke("你好");
#else
        Application::GetInstance().WakeWordInvoke("");
#endif
      }
    } else if (command == "开始配网") {
      if (GetNetworkType() == NetworkType::WIFI) {
        static_cast<WifiBoard&>(GetCurrentBoard()).ResetWifiConfiguration();
      }
    }
  });

  bool ok_to_play_boot_sound = false;
  if (GetNetworkType() == NetworkType::ML307) {
    // 4G 模式无配网概念，可直接播放开机音
    ok_to_play_boot_sound = true;
  } else if (!SsidManager::GetInstance().GetSsidList().empty()) {
    // WiFi 模式：仅当已有保存的 SSID 时（非配网模式）才播放
    ok_to_play_boot_sound = true;
  }
  if (ok_to_play_boot_sound) {
#ifdef CONFIG_POWER_ON_SOUNDS
    if (boot_sound_timer_ == nullptr) {
      esp_timer_create_args_t timer_args = {
          .callback =
              [](void *arg) {
                (void)arg;
                esp_reset_reason_t reason = esp_reset_reason();
                if (reason == ESP_RST_POWERON || reason == ESP_RST_DEEPSLEEP) {
                  Application::GetInstance().PlaySound(
                      Lang::Sounds::OGG_POWER_ON);
                }
              },
          .arg = this,
          .dispatch_method = ESP_TIMER_TASK,
          .name = "boot_sound_timer",
          .skip_unhandled_events = true,
      };
      esp_timer_create(&timer_args, &boot_sound_timer_);
    }
    if (boot_sound_timer_) {
      esp_timer_start_once(boot_sound_timer_, 150 * 1000);
    }
#endif

#ifdef CONFIG_NET_STA_SOUNDS
    esp_event_handler_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID,
        [](void *event_handler_arg, esp_event_base_t event_base,
           int32_t event_id, void *event_data) {
          static bool conn_status = false;
          if (event_id == WIFI_EVENT_STA_CONNECTED) {
            if (conn_status == false) {
              conn_status = true;
              Application::GetInstance().PlaySound(
                  Lang::Sounds::OGG_NET_CONNECT);
            }
          } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
            if (conn_status == true) {
              conn_status = false;
              Application::GetInstance().PlaySound(
                  Lang::Sounds::OGG_NET_DISCONNECT);
            }
          }
        },
        NULL);
#endif
  }
}

AudioCodec *Mz01C3Lcd::GetAudioCodec() { return (AudioCodec *)audio_codec_; }

Display *Mz01C3Lcd::GetDisplay() { return display_; }

Backlight *Mz01C3Lcd::GetBacklight() { return backlight_; }

void Mz01C3Lcd::OnStateChanged() {
  auto state = Application::GetInstance().GetDeviceState();

  if (state == kDeviceStateIdle) {
    ((PmBoardDisplay *)display_)->StartIdleTimer();
  } else {
    ((PmBoardDisplay *)display_)->StopIdleTimer();
  }

  ((PmBoardDisplay *)display_)->PostDeviceState((int)state);

  if (state == kDeviceStateWifiConfiguring) {
    auto &wifi_ap = WifiConfigurationAp::GetInstance();
    char ssid[64];
    snprintf(ssid, sizeof(ssid), "%s", wifi_ap.GetSsid().c_str());
    // ESP_LOGI(TAG, "ap ssid:%s, ssid", wifi_ap.GetSsid().c_str(), ssid);
    ((PmBoardDisplay *)display_)->ShowWifiConfig(ssid);
  }
}

void Mz01C3Lcd::ToastOpen(uint32_t timeout_ms, const char *text) {
  if (GetDisplay() == nullptr || GetDisplay()->GetTheme() == nullptr) {
    return;
  }

  lv_color_t text_color = LvglThemeManager::GetInstance()
                              .GetTheme(GetDisplay()->GetTheme()->name())
                              ->text_color();
  ToastOpen(timeout_ms, text, text_color);
}

void Mz01C3Lcd::ToastOpen(uint32_t timeout_ms, const char *text,
                          lv_color_t text_color) {
  if (toast_cont != NULL && toast_label != NULL) {
    return;
  }
  if (display_ == nullptr) {
    return;
  }

  if (toast_timer_ == nullptr) {
    esp_timer_create_args_t timer_args = {
        .callback =
            [](void *arg) {
              Mz01C3Lcd *board = static_cast<Mz01C3Lcd *>(arg);
              DisplayLockGuard lock(board->display_);
              board->ToastForceClose();
              ESP_LOGI(TAG, "________________ToastOpen timer ended");
            },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "toast_timer",
        .skip_unhandled_events = true,
    };
    esp_timer_create(&timer_args, &toast_timer_);
  }

  toast_cont = lv_obj_create(lv_layer_top());
  lv_obj_set_size(toast_cont, LV_HOR_RES * 2 / 3, LV_SIZE_CONTENT);
  lv_obj_align(toast_cont, LV_ALIGN_BOTTOM_MID, 0, -12);
  lv_obj_remove_flag(toast_cont, LV_OBJ_FLAG_SCROLLABLE);

  toast_label = lv_label_create(toast_cont);
  lv_obj_set_width(toast_label, LV_HOR_RES * 2 / 3 - 16);
  lv_obj_center(toast_label);
  lv_label_set_text(toast_label, text);
  lv_obj_set_style_text_align(toast_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(toast_label, LV_LABEL_LONG_SCROLL);

  if (GetDisplay() == nullptr || GetDisplay()->GetTheme() == nullptr) {
    return;
  }

  if (GetDisplay()->GetTheme()->name() == "light" ||
      GetDisplay()->GetTheme()->name() == "Light") {
    lv_obj_set_style_bg_color(toast_cont, lv_color_white(), 0);
    lv_obj_set_style_text_color(toast_label, text_color, 0);
  } else {
    lv_obj_set_style_bg_color(toast_cont, lv_color_black(), 0);
    lv_obj_set_style_text_color(toast_label, text_color, 0);
  }

  auto font = LvglThemeManager::GetInstance()
                  .GetTheme(GetDisplay()->GetTheme()->name())
                  ->text_font()
                  ->font();
  auto bg_color = LvglThemeManager::GetInstance()
                      .GetTheme(GetDisplay()->GetTheme()->name())
                      ->background_color();
  lv_obj_set_style_text_font(toast_label, font, 0);
  lv_obj_set_style_bg_color(toast_cont, bg_color, 0);

  if (toast_timer_ != nullptr && timeout_ms > 0) {
    ESP_LOGI(TAG, "________________ToastOpen timer started, timeout=%d",
             timeout_ms);
    esp_timer_start_once(toast_timer_, timeout_ms * 1000);
  }
}

void Mz01C3Lcd::ToastForceClose() {
  if (display_ == nullptr) {
    return;
  }

  // DisplayLockGuard lock(display_);

  if (toast_cont != NULL && toast_label != NULL) {
    lv_obj_delete(toast_cont);
    toast_cont = NULL;
    toast_label = NULL;
  }

  if (toast_timer_ != nullptr) {
    esp_timer_stop(toast_timer_);
  }
}
