// recorde_tester.hpp
#include "FreeRTOSConfig.h"
#include "application.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"
#include "portmacro.h"
#include <cstdint>
#include <memory>

#define TAG "RecordeTester"

class RecordeTester {
  bool is_recording = false;
  bool is_playing = false;
  std::vector<std::vector<uint8_t>> list;
  bool should_stop_record = false;
  bool should_stop_play = false;

public:
  static RecordeTester &GetInstance() {
    static RecordeTester instance;
    return instance;
  }
  RecordeTester(const RecordeTester &) = delete;
  RecordeTester &operator=(const RecordeTester &) = delete;

  void Record() {
    xTaskCreate(
        [](void *arg) {
          if(Application::GetInstance().GetAudioService().IsInitialize()==false){
            Application::GetInstance().InitAudioService();
          }else{
            Application::GetInstance().GetAudioService().WaitForPlayCompletion(6000);
          }
          auto tester = static_cast<RecordeTester *>(arg);
          if (tester->is_recording == true) {
            ESP_LOGI(TAG, "has running");
            vTaskDelete(NULL);
            return;
          }

          // 检查是否正在播放，如果是则停止播放
          if (tester->is_playing == true) {
            ESP_LOGI(TAG, "stop playing before recording");
            tester->should_stop_play = true;
            // 等待播放停止
            for (int i = 0; i < 10; i++) { // 最多等待200ms
              if (tester->is_playing == false) {
                break;
              }
              vTaskDelay(pdMS_TO_TICKS(20));
            }
          }

          tester->is_recording = true;
          tester->list.clear();
          auto &audio_service = Application::GetInstance().GetAudioService();
          if (audio_service.IsInitialize() != true) {
            ESP_LOGI(TAG, "audio service not initialize");
            tester->is_recording = false;
            vTaskDelete(NULL);
            return;
          }
          audio_service.ResetDecoder();
          Board::GetInstance().GetAudioCodec()->EnableInput(true);
          Board::GetInstance().GetAudioCodec()->EnableOutput(true);
          vTaskDelay(pdMS_TO_TICKS(300));
          ESP_LOGI(TAG, "start recorde");
          while (1) {
            if (tester->should_stop_record == true) {
              ESP_LOGI(TAG, "stop recorde");
              tester->should_stop_record = false;
              break;
            }
            auto free = esp_get_free_heap_size();
            if (free < 1024 * 16) {
              // 少于16k，直接播放
              tester->Play();
              break;
            }
            // 大于16k，则录制
            TickType_t last = xTaskGetTickCount();
            std::vector<uint8_t> opus_data;
            audio_service.ReadAudioData(opus_data, 16000, 16000 / 1000 * 20);
            tester->list.push_back(opus_data);
            vTaskDelayUntil(&last, pdMS_TO_TICKS(20));
          }
          tester->is_recording = false;
          ESP_LOGI(TAG, "recorde stopped");
          vTaskDelete(NULL);
        },
        "recode_test_recorde", 1024 * 4, this, configMAX_PRIORITIES - 1, NULL);
  }

  void StopRecord() {
    if (is_recording == true) {
      should_stop_record = true;
      ESP_LOGI(TAG, "try to stop recorde");
    } else {
      ESP_LOGI(TAG, "stop failed: no recording");
    }
  }

  void Play() {
    xTaskCreate(
        [](void *arg) {
          auto tester = static_cast<RecordeTester *>(arg);
          if (tester->list.empty()) {
            ESP_LOGI(TAG, "no data to play");
            vTaskDelete(NULL);
            return;
          }
          if (tester->is_recording == true) {
            // 先等待200ms，看看在200ms内，是否停止录制
            for (int i = 0; i < 10; i++) {
              if (tester->should_stop_record == false) {
                // 若录制已经停止，则跳出等待
                break;
              }
              vTaskDelay(pdMS_TO_TICKS(20));
            }
            // 若等待了200ms都还在录制，则不播放了
            if (tester->is_recording == true) {
              ESP_LOGI(TAG, "recording, cannot play");
              vTaskDelete(NULL);
              return;
            }
          }
          // 设置播放状态
          tester->is_playing = true;
          auto &audio_service = Application::GetInstance().GetAudioService();
          if (audio_service.IsInitialize() != true) {
            ESP_LOGI(TAG, "audio service not initialize");
            tester->is_playing = false;
            vTaskDelete(NULL);
            return;
          }
          audio_service.ResetDecoder();
          Board::GetInstance().GetAudioCodec()->EnableInput(true);
          Board::GetInstance().GetAudioCodec()->EnableOutput(true);
          ESP_LOGI(TAG, "start playing");
          for (auto &opus_data : tester->list) {
            // 检查是否需要停止播放
            if (tester->should_stop_play == true) {
              ESP_LOGI(TAG, "stop playing");
              tester->should_stop_play = false;
              break;
            }

            auto opus_packet = std::make_unique<AudioStreamPacket>();
            opus_packet->frame_duration = 20;
            opus_packet->sample_rate = 16000;
            opus_packet->timestamp = 0;
            opus_packet->payload = std::move(opus_data);
            audio_service.PushPacketToDecodeQueue(std::move(opus_packet), true);
          }
          tester->list.clear();
          tester->is_playing = false;
          ESP_LOGI(TAG, "stop playing");
          vTaskDelete(NULL);
        },
        "recode_test_play", 1024 * 4, this, configMAX_PRIORITIES - 1, NULL);
  }

  void StopPlay() {
    if (is_playing == true) {
      should_stop_play = true;
      ESP_LOGI(TAG, "try to stop play");
    } else {
      ESP_LOGI(TAG, "stop failed: no playing");
    }
  }

private:
  RecordeTester() {}
  ~RecordeTester() {
    // 确保在析构时清理所有数据
    list.clear();
  }
};