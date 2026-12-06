#pragma once

#include <cstdint>
#include <cmath>
#include <cstdio>
#include <vector>
#include <dlfcn.h>
#include <mach/mach.h>
#include "imgui.h"

struct Vector2 {
    float x = 0.f, y = 0.f;
};

struct Vector3 {
    float x = 0.f, y = 0.f, z = 0.f;
};

struct Vector4 {
    float x = 0.f, y = 0.f, z = 0.f, w = 0.f;
};

struct Matrix4x4 {
    float m[4][4]{};
};

namespace Offsets {
    // Camera (из твоего дампа)
    constexpr uintptr_t RVA_Camera_get_main             = 0x49220CC;
    constexpr uintptr_t RVA_Camera_WorldToScreenPoint = 0x493F834;

    // PlayerController (TypeDefIndex: 1908)
    constexpr uintptr_t RVA_Player_GetBipedMap        = 0x5646BE4; // HCEHCGBBABCAFDA()
    constexpr uintptr_t Player_PhotonView             = 0x148;
    constexpr uintptr_t Player_PhotonPlayer           = 0x158;

    // BipedMap (TypeDefIndex: 1041)
    constexpr uintptr_t Biped_Head                    = 0x20;
    constexpr uintptr_t Biped_Neck                    = 0x28;
    constexpr uintptr_t Biped_Spine                   = 0x30;
    constexpr uintptr_t Biped_Hip                     = 0x88;
    constexpr uintptr_t Biped_LeftFoot                = 0xA0;
    constexpr uintptr_t Biped_RightFoot               = 0xC0;

    // Стандартный IL2CPP List<T> / Array на arm64
    constexpr uintptr_t Il2CppList_Items              = 0x10;
    constexpr uintptr_t Il2CppList_Size               = 0x18;
    constexpr uintptr_t Il2CppArray_FirstElement      = 0x20;

    // Сюда подставишь реальный указатель на List<PlayerController>* (или найдешь в памяти)
    inline uintptr_t ActivePlayerListPtr              = 0;
}

template <typename T>
inline T Read(uintptr_t address) {
    if (!address || address < 0x100000000ULL || (address & (alignof(T) - 1)) != 0) {
        return T{};
    }
    T value{};
    vm_size_t outSize = 0;
    kern_return_t kr = vm_read_overwrite(
        mach_task_self(),
        static_cast<mach_vm_address_t>(address),
        sizeof(T),
        reinterpret_cast<mach_vm_address_t>(&value),
        &outSize
    );
    if (kr != KERN_SUCCESS || outSize != sizeof(T)) {
        return T{};
    }
    return value;
}

using Il2CppResolveICallFn = void* (*)(const char* name);
using TransformGetPosFn    = void (*)(uintptr_t transform, Vector3* outPos);
using CameraGetMainFn      = uintptr_t (*)();
using WorldToScreenFn      = Vector3 (*)(uintptr_t camera, Vector3 worldPos);
using PlayerGetBipedFn     = uintptr_t (*)(uintptr_t player);

inline TransformGetPosFn GetTransformPosFunc() {
    static TransformGetPosFn fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        auto resolveICall = reinterpret_cast<Il2CppResolveICallFn>(
            dlsym(RTLD_DEFAULT, "il2cpp_resolve_icall")
        );
        if (resolveICall) {
            void* p = resolveICall("UnityEngine.Transform::get_position_Injected(UnityEngine.Vector3&)");
            fn = reinterpret_cast<TransformGetPosFn>(p);
        }
    }
    return fn;
}

inline bool GetBoneWorldPos(uintptr_t bipedMap, uintptr_t boneOffset, Vector3& outPos) {
    TransformGetPosFn getPos = GetTransformPosFunc();
    if (!bipedMap || !getPos) return false;

    uintptr_t boneTransform = Read<uintptr_t>(bipedMap + boneOffset);
    if (!boneTransform || boneTransform < 0x100000000ULL) return false;

    outPos = {};
    getPos(boneTransform, &outPos);
    return true;
}

inline bool ProjectWorldToScreen(uintptr_t moduleBase, uintptr_t camera, const Vector3& worldPos,
                                 float screenW, float screenH, Vector2& outScreen) {
    if (!moduleBase || !camera) return false;
    auto fn = reinterpret_cast<WorldToScreenFn>(moduleBase + Offsets::RVA_Camera_WorldToScreenPoint);
    if (!fn) return false;

    Vector3 sp = fn(camera, worldPos);
    if (sp.z <= 0.01f) return false;

    outScreen.x = sp.x;
    outScreen.y = screenH - sp.y;
    return true;
}

// Оставлено для совместимости с твоим render_metal.mm
inline Matrix4x4 GetCurrentViewProj(uintptr_t moduleBase) {
    (void)moduleBase;
    return Matrix4x4{};
}

inline void RenderWallhack(uintptr_t moduleBase, float screenW, float screenH, const Matrix4x4& viewProj) {
    (void)viewProj;
    if (!moduleBase || screenW <= 1.f || screenH <= 1.f) return;

    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    if (!draw) return;

    auto getMainCam = reinterpret_cast<CameraGetMainFn>(moduleBase + Offsets::RVA_Camera_get_main);
    uintptr_t mainCam = getMainCam ? getMainCam() : 0;

    uintptr_t playerList = Offsets::ActivePlayerListPtr;
    int count = 0;
    uintptr_t itemsArray = 0;

    if (playerList) {
        count = Read<int>(playerList + Offsets::Il2CppList_Size);
        if (count < 0 || count > 64) count = 0;
        itemsArray = Read<uintptr_t>(playerList + Offsets::Il2CppList_Items);
    }

    auto getBiped = reinterpret_cast<PlayerGetBipedFn>(moduleBase + Offsets::RVA_Player_GetBipedMap);

    ImU32 enemyColor = IM_COL32(255, 45, 45, 255);
    ImU32 lineColor  = IM_COL32(255, 255, 255, 180);

    int drawnCount = 0;
    if (mainCam && getBiped && itemsArray && count > 0) {
        for (int i = 0; i < count; ++i) {
            uintptr_t playerPtr = Read<uintptr_t>(itemsArray + Offsets::Il2CppArray_FirstElement + (i * sizeof(uintptr_t)));
            if (!playerPtr) continue;

            uintptr_t biped = getBiped(playerPtr);
            if (!biped) continue;

            Vector3 headPos{}, lFootPos{}, rFootPos{};
            if (!GetBoneWorldPos(biped, Offsets::Biped_Head, headPos)) continue;

            Vector3 feetPos = headPos;
            feetPos.y -= 1.65f;
            bool okL = GetBoneWorldPos(biped, Offsets::Biped_LeftFoot, lFootPos);
            bool okR = GetBoneWorldPos(biped, Offsets::Biped_RightFoot, rFootPos);
            if (okL && okR) {
                feetPos.x = (lFootPos.x + rFootPos.x) * 0.5f;
                feetPos.y = (lFootPos.y < rFootPos.y) ? lFootPos.y : rFootPos.y;
                feetPos.z = (lFootPos.z + rFootPos.z) * 0.5f;
            } else if (okL) {
                feetPos = lFootPos;
            } else if (okR) {
                feetPos = rFootPos;
            }

            Vector3 topWorld{ headPos.x, headPos.y + 0.22f, headPos.z };
            Vector3 botWorld{ feetPos.x, feetPos.y - 0.08f, feetPos.z };

            Vector2 screenFeet{}, screenHead{};
            if (ProjectWorldToScreen(moduleBase, mainCam, botWorld, screenW, screenH, screenFeet) &&
                ProjectWorldToScreen(moduleBase, mainCam, topWorld, screenW, screenH, screenHead)) {

                float boxHeight = std::fabs(screenFeet.y - screenHead.y);
                if (boxHeight < 3.f || boxHeight > screenH * 1.5f) continue;

                float boxWidth  = boxHeight * 0.48f;
                float centerX   = (screenHead.x + screenFeet.x) * 0.5f;

                float left   = centerX - boxWidth * 0.5f;
                float top    = (screenHead.y < screenFeet.y) ? screenHead.y : screenFeet.y;
                float right  = centerX + boxWidth * 0.5f;
                float bottom = (screenHead.y > screenFeet.y) ? screenHead.y : screenFeet.y;

                draw->AddRect(ImVec2(left, top), ImVec2(right, bottom), enemyColor, 0.0f, 0, 1.5f);
                draw->AddLine(ImVec2(screenW * 0.5f, 0.0f), ImVec2(screenHead.x, top), lineColor, 1.0f);
                ++drawnCount;
            }
        }
    }

    // Небольшой статус в углу экрана, чтобы сразу видеть, нашлась ли камера и список игроков
    ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_Once);
    ImGui::Begin("SO2 ESP Status", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
    ImGui::Text("Base: 0x%llX", static_cast<unsigned long long>(moduleBase));
    ImGui::Text("MainCam: 0x%llX", static_cast<unsigned long long>(mainCam));
    ImGui::Text("ListPtr: 0x%llX | Count: %d", static_cast<unsigned long long>(playerList), count);
    ImGui::Text("Drawn: %d", drawnCount);
    ImGui::End();
}
