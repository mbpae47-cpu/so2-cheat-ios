#import <Foundation/Foundation.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <unistd.h>
#include <cstring>
#include <cstdint>
#include "cheat_logic.h"

void InitMetalHook();

static bool g_MetalHookStarted = false;

uintptr_t GetUnityFrameworkBase() {
    uint32_t imageCount = _dyld_image_count();
    for (uint32_t i = 0; i < imageCount; ++i) {
        const char* imageName = _dyld_get_image_name(i);
        if (!imageName) continue;

        if (std::strstr(imageName, "UnityFramework") != nullptr) {
            const struct mach_header_64* header =
                reinterpret_cast<const struct mach_header_64*>(_dyld_get_image_header(i));
            intptr_t slide = _dyld_get_image_vmaddr_slide(i);

            if (header != nullptr) {
                return reinterpret_cast<uintptr_t>(header);
            }
            return static_cast<uintptr_t>(0x100000000ULL + slide);
        }
    }
    return 0;
}

static void* CheatInitThread(void* arg) {
    (void)arg;

    uintptr_t base = 0;
    int attempts = 0;
    while (attempts < 300) { // ждём до ~30 сек пока загрузится UnityFramework
        base = GetUnityFrameworkBase();
        if (base != 0) {
            break;
        }
        usleep(100000); // 100 мс
        ++attempts;
    }

    if (base != 0 && !g_MetalHookStarted) {
        g_MetalHookStarted = true;
        // Даём движку секунду на первичную инициализацию графического слоя
        usleep(1000000);
        InitMetalHook();
    }

    return nullptr;
}

__attribute__((constructor))
static void OnDylibLoaded() {
    pthread_t thread;
    if (pthread_create(&thread, nullptr, CheatInitThread, nullptr) == 0) {
        pthread_detach(thread);
    }
}
