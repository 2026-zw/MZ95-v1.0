#ifndef _VB6824_AUDIO_CODEC_H
#define _VB6824_AUDIO_CODEC_H

#include "audio_codec.h"
#include <driver/gpio.h>
#include <esp_timer.h>
#include "vb6824.h"
#include <functional>

#include "freertos/timers.h"

#if (defined(CONFIG_VB6824_TYPE_OPUS_16K_20MS) || defined(CONFIG_VB6824_TYPE_OPUS_16K_20MS_PCM_16K)) && !defined(CONFIG_USE_AUDIO_CODEC_ENCODE_OPUS)
#include <atomic>
#include <opus_decoder.h>
#endif

/** VB6824 串口音频适配器，按模块固件格式向上层提供 PCM 或 Opus。 */
class VbAduioCodec : public AudioCodec {
private:
    void ready();
    void WakeUp(std::string command);
    /** 读满 samples 个 PCM 采样；Opus 模块先解码，并保留跨次读取的余量。 */
    virtual int Read(int16_t* dest, int samples) override;
#ifdef CONFIG_USE_AUDIO_CODEC_ENCODE_OPUS
    virtual int Read(uint8_t* dest, int samples) override;
#endif
    virtual int Write(const int16_t* data, int samples) override;
#ifdef CONFIG_USE_AUDIO_CODEC_DECODE_OPUS
    virtual int Write(uint8_t* opus, int samples) override;
#endif
    std::function<void(std::string)> on_wake_up_;
    bool frist_volume_is_set = false;
#if (defined(CONFIG_VB6824_TYPE_OPUS_16K_20MS) || defined(CONFIG_VB6824_TYPE_OPUS_16K_20MS_PCM_16K)) && !defined(CONFIG_USE_AUDIO_CODEC_ENCODE_OPUS)
    OpusDecoderWrapper input_decoder_{16000, 1, 20};
    std::vector<uint8_t> input_opus_;
    std::vector<int16_t> input_pcm_;
    size_t input_pcm_offset_ = 0;
    // 输入开关只发送复位请求，缓冲与解码器由采集任务独占修改。
    std::atomic<bool> input_reset_pending_{false};
#endif
    void OtaEvent(vb6824_evt_t event_id, uint32_t data);
    std::string GenDevCode();

public:
    VbAduioCodec(gpio_num_t tx, gpio_num_t rx);
    void OnWakeUp(std::function<void(std::string)> callback);
    void SetOutputVolume(int volume) override;
    virtual void Start() override;
#ifdef CONFIG_USE_AUDIO_CODEC_ENCODE_OPUS
    virtual bool InputData(std::vector<uint8_t>& opus) override;
#endif
    /** 切换输入，重新启用时通知采集任务复位 Opus 解码状态。 */
    virtual void EnableInput(bool enable) override;
    virtual void EnableOutput(bool enable) override; 
    /** 清空 VB6824 的待发送语音，防止关机音后继续播报旧回复。 */
    void DiscardPendingOutput() override;
    int OtaStart(uint8_t mode=0);
    bool InOtaMode(bool reShowIfInOta);
    enum{
        OTA_ERR_NOT_CONNECTED = 0,
        OTA_ERR_NOT_SUPPORT = 1,
        OTA_ERR_IN_OTA_MODE = 2,
        OTA_ERR_OTHER = 3,
        OTA_OK = 4
    };
};

#endif
