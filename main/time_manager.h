// time_manager.h
#ifndef TIME_MANAGER_H
#define TIME_MANAGER_H

#include <string>
#include <sys/time.h>
#include <ctime>
#include "settings.h"

class TimeManager {
public:
    static TimeManager& GetInstance() {
        static TimeManager instance;
        return instance;
    }

    // 获取系统时间
    bool GetSystemTime(struct timeval& tv);
    
    // 获取系统时区
    std::string GetSystemTimeZone();
    
    // 保存时间和时区到设置
    void SaveTimeSettings();
    
    // 从设置加载时间和时区并设置到系统
    bool LoadTimeSettings();
    
    // 设置系统时间
    bool SetSystemTime(const struct timeval& tv);
    
    // 设置系统时区
    bool SetSystemTimeZone(const std::string& tz_str);
    bool SetSystemTimeZone(int offset_hours); // +为东，-为西
    
    // 获取当前时间和时区信息的字符串表示
    std::string GetTimeString();
    std::string GetTimeZoneString();

private:
    TimeManager();
    ~TimeManager();
    
    // 禁止拷贝构造和赋值
    TimeManager(const TimeManager&) = delete;
    TimeManager& operator=(const TimeManager&) = delete;
    
    struct timeval tv_;
    std::string tz_str_;
};

#endif // TIME_MANAGER_H