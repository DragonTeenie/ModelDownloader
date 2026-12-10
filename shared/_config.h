#pragma once

#define MODELDOWNLOADER_EXPORT __attribute__((visibility("default")))
#ifdef __cplusplus
#define MODELDOWNLOADER_EXPORT_FUNC extern "C" MODELDOWNLOADER_EXPORT
#else
#define MODELDOWNLOADER_EXPORT_FUNC MODELDOWNLOADER_EXPORT
#endif
