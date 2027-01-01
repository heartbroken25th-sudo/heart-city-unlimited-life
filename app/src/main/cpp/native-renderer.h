#pragma once

#include <android/log.h>
#include <GLES3/gl3.h>

#define HC_LOG_TAG "HeartCityNative"

#define HC_LOGI(...) __android_log_print(ANDROID_LOG_INFO,  HC_LOG_TAG, __VA_ARGS__)
#define HC_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, HC_LOG_TAG, __VA_ARGS__)
