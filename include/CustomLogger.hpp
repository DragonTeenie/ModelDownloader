#pragma once

#include "paper2_scotland2/shared/logger.hpp"

#define MODELDOWNLOADER_LOG_TAG "ModelDownloader"

#define LOG_INFO(str, ...) Paper::Logger::fmtLogTag<Paper::LogLevel::INF>(str, MODELDOWNLOADER_LOG_TAG __VA_OPT__(, __VA_ARGS__))
#define LOG_DEBUG(str, ...) Paper::Logger::fmtLogTag<Paper::LogLevel::DBG>(str, MODELDOWNLOADER_LOG_TAG __VA_OPT__(, __VA_ARGS__))
#define LOG_ERROR(str, ...) Paper::Logger::fmtLogTag<Paper::LogLevel::ERR>(str, MODELDOWNLOADER_LOG_TAG __VA_OPT__(, __VA_ARGS__))
#define LOG_CRITICAL(str, ...) Paper::Logger::fmtLogTag<Paper::LogLevel::CRIT>(str, MODELDOWNLOADER_LOG_TAG __VA_OPT__(, __VA_ARGS__))
