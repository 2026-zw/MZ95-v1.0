#pragma once

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "mcp_server.h"
#include "mz_servo.h"

static const char *kMcpServoTag = "McpServo";

extern QueueHandle_t Mz01C3Lcd_servo_queue_;

class McpServoController {
public:
  static McpServoController &GetInstance() {
    static McpServoController instance;
    return instance;
  }

  static void SendServoAction(int servo_idx) {
    if (Mz01C3Lcd_servo_queue_) {
      xQueueSend(Mz01C3Lcd_servo_queue_, &servo_idx, 0);
    }
  }

  void Init() {
    McpServer::GetInstance().AddTool(
        "self.set_servo_angle",
        "控制指定舵机旋转到指定角度。servo_id为舵机编号(0-2): 0=左手, "
        "1=右手, 2=头部。angle为目标角度(0-180)。",
        PropertyList({Property("servo_id", kPropertyTypeInteger, 0, 2),
                      Property("angle", kPropertyTypeInteger, 0, 180)}),
        [](const PropertyList &props) -> ReturnValue {
          int id = props["servo_id"].value<int>();
          int angle = props["angle"].value<int>();
          auto *h = mz_servo_get_handle(id);
          if (!h) {
            return std::string("error: invalid servo_id");
          }
          mz_servo_set_angle(h, (float)angle);
          ESP_LOGI(kMcpServoTag, "servo %d -> %d deg", id, angle);
          return true;
        });

    McpServer::GetInstance().AddTool(
        "self.get_servo_angle",
        "获取指定舵机的当前角度。servo_id为舵机编号(0-2): 0=左手, "
        "1=右手, 2=头部。",
        PropertyList({Property("servo_id", kPropertyTypeInteger, 0, 2)}),
        [](const PropertyList &props) -> ReturnValue {
          int id = props["servo_id"].value<int>();
          auto *h = mz_servo_get_handle(id);
          if (!h) {
            return std::string("error: invalid servo_id");
          }
          float angle = mz_servo_get_angle(h);
          return "{\"servo_id\":" + std::to_string(id) +
                 ",\"angle\":" + std::to_string((int)angle) + "}";
        });

    McpServer::GetInstance().AddTool(
        "self.action_swing_hand",
        "控制机器人摆动左手或右手。hand为\"left\"摆动左手, "
        "\"right\"摆动右手。舵机会左右摆动90度后回到中间位置。",
        PropertyList({Property("hand", kPropertyTypeString)}),
        [](const PropertyList &props) -> ReturnValue {
          std::string hand = props["hand"].value<std::string>();
          int id = (hand == "left") ? 0 : 1;
          SendServoAction(id);
          return true;
        });

    // 头部转动控制
    McpServer::GetInstance().AddTool(
        "self.action_turn_head",
        "控制机器人头部左右转动。direction可选值: left(向左转), "
        "right(向右转), center(回到中间位置)。也可以指定具体角度angle(0-180)，默认90度。",
        PropertyList({Property("direction", kPropertyTypeString, std::string("center")),
                      Property("angle", kPropertyTypeInteger, 90, 0, 180)}),
        [](const PropertyList &props) -> ReturnValue {
          auto *h = mz_servo_get_handle(2);  // 头部舵机
          if (!h) {
            return std::string("error: head servo not available");
          }

          int angle = props["angle"].value<int>();
          std::string direction = props["direction"].value<std::string>();

          // 如果 angle 不是默认值90，说明用户指定了角度，优先使用角度
          if (angle != 90 || direction == "center") {
            mz_servo_set_angle(h, (float)angle);
            ESP_LOGI(kMcpServoTag, "head -> %d deg", angle);
            return true;
          }

          // 根据 direction 设置角度
          if (direction == "left") {
            angle = 45;  // 向左转
          } else if (direction == "right") {
            angle = 135; // 向右转
          }

          mz_servo_set_angle(h, (float)angle);
          ESP_LOGI(kMcpServoTag, "head %s -> %d deg", direction.c_str(), angle);
          return true;
        });

    // 头部摇摆动作
    McpServer::GetInstance().AddTool(
        "self.action_shake_head",
        "控制机器人头部左右摇摆。类似摇头动作，会来回摆动后回到中间。times为摇摆次数(1-5)，默认2次。",
        PropertyList({Property("times", kPropertyTypeInteger, 2, 1, 5)}),
        [](const PropertyList &props) -> ReturnValue {
          auto *h = mz_servo_get_handle(2);  // 头部舵机
          if (!h) {
            return std::string("error: head servo not available");
          }

          int times = props["times"].value<int>();

          for (int i = 0; i < times; i++) {
            mz_servo_set_angle(h, 45);   // 左
            vTaskDelay(pdMS_TO_TICKS(300));
            mz_servo_set_angle(h, 135);  // 右
            vTaskDelay(pdMS_TO_TICKS(300));
          }
          mz_servo_set_angle(h, 90);     // 回中
          ESP_LOGI(kMcpServoTag, "head shake %d times", times);
          return true;
        });

    McpServer::GetInstance().AddTool(
        "self.action_move",
        "控制机器人执行动作。action可选值: forward(前进), "
        "backward(后退), turn_left(向左转), turn_right(向右转), "
        "wave_left(招左手), wave_right(招右手), "
        "celebrate(庆祝-双手摆动)。",
        PropertyList({Property("action", kPropertyTypeString)}),
        [](const PropertyList &props) -> ReturnValue {
          std::string action = props["action"].value<std::string>();
          if (action == "forward") {
            auto *s0 = mz_servo_get_handle(0);
            auto *s1 = mz_servo_get_handle(1);
            if (s0 && s1) {
              mz_servo_set_angle(s0, 45);
              mz_servo_set_angle(s1, 135);
              vTaskDelay(pdMS_TO_TICKS(300));
              mz_servo_set_angle(s0, 135);
              mz_servo_set_angle(s1, 45);
              vTaskDelay(pdMS_TO_TICKS(300));
              mz_servo_set_angle(s0, 90);
              mz_servo_set_angle(s1, 90);
            }
          } else if (action == "backward") {
            auto *s0 = mz_servo_get_handle(0);
            auto *s1 = mz_servo_get_handle(1);
            if (s0 && s1) {
              mz_servo_set_angle(s0, 135);
              mz_servo_set_angle(s1, 45);
              vTaskDelay(pdMS_TO_TICKS(300));
              mz_servo_set_angle(s0, 45);
              mz_servo_set_angle(s1, 135);
              vTaskDelay(pdMS_TO_TICKS(300));
              mz_servo_set_angle(s0, 90);
              mz_servo_set_angle(s1, 90);
            }
          } else if (action == "turn_left") {
            auto *s0 = mz_servo_get_handle(0);
            auto *s1 = mz_servo_get_handle(1);
            if (s0 && s1) {
              mz_servo_set_angle(s0, 45);
              mz_servo_set_angle(s1, 45);
              vTaskDelay(pdMS_TO_TICKS(300));
              mz_servo_set_angle(s0, 90);
              mz_servo_set_angle(s1, 90);
            }
          } else if (action == "turn_right") {
            auto *s0 = mz_servo_get_handle(0);
            auto *s1 = mz_servo_get_handle(1);
            if (s0 && s1) {
              mz_servo_set_angle(s0, 135);
              mz_servo_set_angle(s1, 135);
              vTaskDelay(pdMS_TO_TICKS(300));
              mz_servo_set_angle(s0, 90);
              mz_servo_set_angle(s1, 90);
            }
          } else if (action == "wave_left") {
            auto *h = mz_servo_get_handle(0);
            if (h) {
              mz_servo_set_angle(h, 180);
              vTaskDelay(pdMS_TO_TICKS(200));
              mz_servo_set_angle(h, 140);
              vTaskDelay(pdMS_TO_TICKS(200));
              mz_servo_set_angle(h, 180);
              vTaskDelay(pdMS_TO_TICKS(200));
              mz_servo_set_angle(h, 90);
            }
          } else if (action == "wave_right") {
            auto *h = mz_servo_get_handle(1);
            if (h) {
              mz_servo_set_angle(h, 180);
              vTaskDelay(pdMS_TO_TICKS(200));
              mz_servo_set_angle(h, 140);
              vTaskDelay(pdMS_TO_TICKS(200));
              mz_servo_set_angle(h, 180);
              vTaskDelay(pdMS_TO_TICKS(200));
              mz_servo_set_angle(h, 90);
            }
          } else if (action == "celebrate") {
            auto *s0 = mz_servo_get_handle(0);
            auto *s1 = mz_servo_get_handle(1);
            for (int i = 0; i < 3; i++) {
              if (s0) mz_servo_set_angle(s0, 45);
              if (s1) mz_servo_set_angle(s1, 135);
              vTaskDelay(pdMS_TO_TICKS(250));
              if (s0) mz_servo_set_angle(s0, 135);
              if (s1) mz_servo_set_angle(s1, 45);
              vTaskDelay(pdMS_TO_TICKS(250));
            }
            if (s0) mz_servo_set_angle(s0, 90);
            if (s1) mz_servo_set_angle(s1, 90);
          } else {
            return std::string("error: unknown action '") + action + "'";
          }
          ESP_LOGI(kMcpServoTag, "action: %s", action.c_str());
          return true;
        });
  }

private:
  McpServoController() = default;
};
