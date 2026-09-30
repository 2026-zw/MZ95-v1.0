#include "gear_motor.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "driver/rmt_tx.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_reg.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "GearMotor";

/*
 * 齿轮马达驱动板 - 专用接口脉冲协议（GPIO14接专用接口信号脚）：
 *   位编码: 1=高1.5ms+低0.5ms, 0=高0.5ms+低1.5ms
 *   状态码(MSB先发): 10=正转 01=反转 00/11=停止
 *   开机: 拉高>100ms
 *   切换: 拉低2ms → 2位数据 → 拉高>100ms维持
 *
 * ⚠️ RMT 关键坑：duration=0 是 RMT 的"传输结束标记"。
 *   上一版 make_symbol 把 duration1 设 0（想只用第一相），结果 RMT 发完
 *   每个符号的第一相就停了，实际只发出"2ms低+eot拉高"，2个数据位根本没发
 *   （proto=2051us 而非 6000us 就是铁证）。修复：每个符号两相都用满，
 *   不留任何 duration=0，由驱动层的 eot_level 收尾。
 */

/* 时序参数（微秒） */
#define T_BIT1_HIGH_US   1500
#define T_BIT1_LOW_US     500
#define T_BIT0_HIGH_US    500
#define T_BIT0_LOW_US    1500
#define T_READY_LOW_US   2000
#define T_MAINTAIN_MS     500
#define T_POWER_ON_MS     500

/* RMT 分辨率：1MHz = 1 tick = 1us */
#define RMT_RESOLUTION_HZ  (1000 * 1000)
/* RMT 单个 duration 字段 15bit，最大 32767us，长时段按 30000us 切块 */
#define RMT_CHUNK_US       30000

static gpio_num_t s_gpio = GPIO_NUM_NC;
static SemaphoreHandle_t s_mutex = NULL;
static rmt_channel_handle_t s_rmt_chan = NULL;
static rmt_encoder_handle_t s_rmt_encoder = NULL;
static bool s_powered_on = false;

/*
 * 用RMT发送一段持续电平（用于开机高/释放低）。
 *   level: 1=持续高(开机/维持), 0=持续低(释放)
 *   ms:    持续时长(毫秒)
 * 每个符号两相都用同电平填满(不留duration=0)，最后由 eot_level=level 保持。
 */
static void rmt_hold(uint8_t level, int ms)
{
    if (s_rmt_chan == NULL || s_rmt_encoder == NULL) return;

    rmt_symbol_word_t symbols[40];
    int idx = 0;
    int total_us = ms * 1000;
    while (total_us > 0 && idx < 40) {
        int chunk0 = total_us > RMT_CHUNK_US ? RMT_CHUNK_US : total_us;
        symbols[idx].duration0 = chunk0;
        symbols[idx].level0 = level;
        total_us -= chunk0;
        int chunk1 = total_us > RMT_CHUNK_US ? RMT_CHUNK_US : (total_us > 0 ? total_us : 1);
        symbols[idx].duration1 = chunk1;   /* 必须非0，否则RMT提前结束 */
        symbols[idx].level1 = level;
        total_us -= chunk1;
        idx++;
    }

    rmt_transmit_config_t tx_config = {
        .loop_count = 0,
        .flags.eot_level = level,   /* 发完保持该电平 */
    };
    esp_err_t ret = rmt_transmit(s_rmt_chan, s_rmt_encoder, symbols,
                                 idx * sizeof(rmt_symbol_word_t), &tx_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "rmt_hold transmit failed: %s", esp_err_to_name(ret));
        return;
    }
    /* 等待时长必须 >= 发送时长，否则会 flush timeout（发送500ms但只等200ms） */
    rmt_tx_wait_all_done(s_rmt_chan, ms + 100);
}

/*
 * 用 RMT 发送2位命令。
 *   cmd: 0b10正转 0b01反转 0b00停止
 *   msb_first: 1=高位先发
 *
 * 波形：低2ms(准备) → 第一位(高+低) → 第二位(高+低) → 高维持
 *
 * 重排成3个"两相都满"的符号(避免 duration=0 被当成结束标记)：
 *   符号0: [低2ms 准备]      + [位0 高电平]
 *   符号1: [位0 低电平]      + [位1 高电平]
 *   符号2: [位1 低电平]      + [1us 高 → eot维持]
 * eot_level=1 在最后保持高电平(维持态)。
 *
 * 完整序列 2ms+2ms+2ms = 6ms，proto 应显示 ≈6000us（若 ≈2000us 说明又被截断）。
 */
static void send_command_raw(uint8_t cmd, int msb_first)
{
    if (s_gpio == GPIO_NUM_NC || s_mutex == NULL || s_rmt_chan == NULL) return;

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    int inlvl_before = gpio_get_level(s_gpio);

    /* 解析2位（msb_first: b0先发） */
    uint8_t b0, b1;
    if (msb_first) {
        b0 = (cmd >> 1) & 0x01;
        b1 = cmd & 0x01;
    } else {
        b0 = cmd & 0x01;
        b1 = (cmd >> 1) & 0x01;
    }
    /* 每位的高/低电平时长 */
    uint16_t b0_hi = b0 ? T_BIT1_HIGH_US : T_BIT0_HIGH_US;
    uint16_t b0_lo = b0 ? T_BIT1_LOW_US  : T_BIT0_LOW_US;
    uint16_t b1_hi = b1 ? T_BIT1_HIGH_US : T_BIT0_HIGH_US;
    uint16_t b1_lo = b1 ? T_BIT1_LOW_US  : T_BIT0_LOW_US;

    /* 3个符号，每个两相都满 */
    rmt_symbol_word_t symbols[3];
    /* 符号0: 准备低2ms + 位0高 */
    symbols[0].duration0 = T_READY_LOW_US; symbols[0].level0 = 0;
    symbols[0].duration1 = b0_hi;          symbols[0].level1 = 1;
    /* 符号1: 位0低 + 位1高 */
    symbols[1].duration0 = b0_lo;          symbols[1].level0 = 0;
    symbols[1].duration1 = b1_hi;          symbols[1].level1 = 1;
    /* 符号2: 位1低 + 1us高(→eot维持) */
    symbols[2].duration0 = b1_lo;          symbols[2].level0 = 0;
    symbols[2].duration1 = 1;              symbols[2].level1 = 1;  /* 非零，eot接管保持高 */

    int64_t t_start = esp_timer_get_time();

    rmt_transmit_config_t tx_config = {
        .loop_count = 0,
        .flags.eot_level = 1,   /* 发送结束保持高（维持态） */
    };
    esp_err_t ret = rmt_transmit(s_rmt_chan, s_rmt_encoder, symbols,
                                 3 * sizeof(rmt_symbol_word_t), &tx_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "rmt_transmit failed: %s", esp_err_to_name(ret));
        xSemaphoreGive(s_mutex);
        return;
    }
    rmt_tx_wait_all_done(s_rmt_chan, 100);

    int32_t proto_us = (int32_t)(esp_timer_get_time() - t_start);

    /* 维持段：eot_level=1已保持高，等够>100ms让驱动板锁存 */
    vTaskDelay(pdMS_TO_TICKS(T_MAINTAIN_MS));

    ESP_LOGI(TAG, "cmd=%d%d %s proto=%dus (inlvl before=%d after=%d) [RMT]",
             (cmd >> 1) & 1, cmd & 1, msb_first ? "MSB" : "LSB", proto_us,
             inlvl_before, gpio_get_level(s_gpio));
    xSemaphoreGive(s_mutex);
}

void gear_motor_init(gpio_num_t gpio)
{
    s_gpio = gpio;

    /* 配置GPIO为INPUT_OUTPUT（RMT接管输出，读回输入需此模式） */
    gpio_config_t io_conf = {};
    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.mode = GPIO_MODE_INPUT_OUTPUT;
    io_conf.pin_bit_mask = (1ULL << gpio);
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    esp_err_t ret = gpio_config(&io_conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "gpio_config(GPIO%d) failed: %s", gpio, esp_err_to_name(ret));
        return;
    }
    gpio_set_drive_capability(gpio, GPIO_DRIVE_CAP_3);

    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
    }

    /* 配置 RMT TX 通道 */
    rmt_tx_channel_config_t rmt_cfg = {
        .gpio_num = gpio,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = RMT_RESOLUTION_HZ,  /* 1us/tick */
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
    };
    ret = rmt_new_tx_channel(&rmt_cfg, &s_rmt_chan);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "rmt_new_tx_channel failed: %s", esp_err_to_name(ret));
        return;
    }
    ret = rmt_enable(s_rmt_chan);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "rmt_enable failed: %s", esp_err_to_name(ret));
        return;
    }

    /* copy 编码器：直接发送 rmt_symbol_word_t 数组 */
    rmt_copy_encoder_config_t copy_cfg = {};
    ret = rmt_new_copy_encoder(&copy_cfg, &s_rmt_encoder);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "rmt_new_copy_encoder failed: %s", esp_err_to_name(ret));
        return;
    }

    /*
     * 开机：用RMT发持续高电平500ms。
     * ⚠️ 不能用gpio_set_level——rmt_enable后RMT接管输出，idle=低，
     *    gpio_set_level(1)只写寄存器，引脚仍为低。RMT发高+eot_level=1
     *    才真正把引脚拉高>100ms让驱动板开机。
     */
    rmt_hold(1, T_POWER_ON_MS);
    s_powered_on = true;

    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_LOGI(TAG, "init GPIO%d RMT ok, POWER ON(RMT高%dms), inlvl=%d",
             gpio, T_POWER_ON_MS, gpio_get_level(gpio));
}

void gear_motor_power_on(void)
{
    if (s_gpio == GPIO_NUM_NC) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    rmt_hold(1, T_POWER_ON_MS);
    s_powered_on = true;
    ESP_LOGI(TAG, "POWER ON (RMT高, inlvl=%d)", gpio_get_level(s_gpio));
    xSemaphoreGive(s_mutex);
}

void gear_motor_idle(void)
{
    if (s_gpio == GPIO_NUM_NC) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    /* 用RMT拉低释放驱动板（eot_level=0保持低），让按钮能关机 */
    rmt_hold(0, 100);
    s_powered_on = false;
    ESP_LOGI(TAG, "IDLE (RMT低，释放驱动板, inlvl=%d)", gpio_get_level(s_gpio));
    xSemaphoreGive(s_mutex);
}

void gear_motor_forward(void)
{
    if (!s_powered_on) gear_motor_power_on();
    send_command_raw(0b10, 1);
}

void gear_motor_reverse(void)
{
    if (!s_powered_on) gear_motor_power_on();
    send_command_raw(0b01, 1);
}

void gear_motor_stop(void)
{
    if (!s_powered_on) gear_motor_power_on();
    send_command_raw(0b00, 1);
}

void gear_motor_test_cmd(uint8_t cmd, int msb_first)
{
    if (!s_powered_on) gear_motor_power_on();
    send_command_raw(cmd, msb_first);
}
