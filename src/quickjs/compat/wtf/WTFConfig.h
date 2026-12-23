#pragma once

struct LokmaWTFConfig {
    int sigThreadSuspendResume;
};

inline constexpr LokmaWTFConfig g_wtfConfig { 0 };
