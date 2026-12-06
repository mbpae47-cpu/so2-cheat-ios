#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <vector>
#include <cmath>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include "imgui.h"

struct EspVec2 { float x = 0.f, y = 0.f; };
struct EspVec3 { float x = 0.f, y = 0.f, z = 0.f; };

struct EspBox {
    bool valid = false;
    float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
    EspVec2 head2D{};
    EspVec2 foot2D{};
    float distance = 0.f;
    uintptr_t playerPtr = 0;
};

namespace EspOffsets {
    // Camera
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

    // IL2CPP List<T> / Array (arm64)
    constexpr uintptr_t Il2CppList_Items              = 0x10;
    constexpr uintptr_t Il2CppList_Size               = 0x18;
    constexpr uintptr_t Il2CppArray_FirstElement      = 0x20;
}

class EspEngine {
public:
    uintptr_t baseAddr = 0;
    uintptr_t playerListPtr = 0;

    using ResolveICallFn = void* (*)(const char* name);
    using GetPosInjectedFn = void (*)(uintptr_t transform, EspVec3* outPos);
    using CameraGetMainFn = uintptr_t (*)();
    using WorldToScreenFn = EspVec3 (*)(uintptr_t camera, EspVec3 worldPos);
    using GetBipedFn = uintptr_t (*)(uintptr_t player);

    GetPosInjectedFn fnGetPosInjected = nullptr;

    template <typename T>
    static bool SafeRead(uintptr_t addr, T& out) {
        if (addr < 0x100000000ULL || (addr & (alignof(T) - 1)) != 0) return false;
        vm_size_t outSize = 0;
        kern_return_t kr = vm_read_overwrite(
            mach_task_self(),
            static_cast<mach_vm_address_t>(addr),
            sizeof(T),
            reinterpret_cast<mach_vm_address_t>(&out),
            &outSize
        );
        return (kr == KERN_SUCCESS && outSize == sizeof(T));
    }

    bool InitWithBase(uintptr_t knownBase, ResolveICallFn resolveICall) {
        baseAddr = knownBase;
        if (resolveICall && !fnGetPosInjected) {
            void* p = resolveICall("UnityEngine.Transform::get_position_Injected(UnityEngine.Vector3&)");
            fnGetPosInjected = reinterpret_cast<GetPosInjectedFn>(p);
        }
        return (baseAddr != 0);
    }

    bool GetTransformPos(uintptr_t transformPtr, EspVec3& outPos) const {
        if (!transformPtr || !fnGetPosInjected) return false;
        outPos = {};
        fnGetPosInjected(transformPtr, &outPos);
        return true;
    }

    uintptr_t GetMainCamera() const {
        if (!baseAddr) return 0;
        auto fn = reinterpret_cast<CameraGetMainFn>(baseAddr + EspOffsets::RVA_Camera_get_main);
        return fn ? fn() : 0;
    }

    bool WorldToScreen(uintptr_t camera, const EspVec3& worldPos, float screenW, float screenH, EspVec2& out2D) const {
        if (!baseAddr || !camera) return false;
        auto fn = reinterpret_cast<WorldToScreenFn>(baseAddr + EspOffsets::RVA_Camera_WorldToScreenPoint);
        if (!fn) return false;

        EspVec3 sp = fn(camera, worldPos);
        if (sp.z <= 0.01f) return false;

        out2D.x = sp.x;
        out2D.y = screenH - sp.y;
        return true;
    }

    void CollectPlayers(std::vector<uintptr_t>& outPlayers) const {
        outPlayers.clear();
        if (!playerListPtr) return;

        int32_t size = 0;
        uintptr_t itemsArray = 0;
        if (!SafeRead(playerListPtr + EspOffsets::Il2CppList_Size, size)) return;
        if (size <= 0 || size > 64) return;
        if (!SafeRead(playerListPtr + EspOffsets::Il2CppList_Items, itemsArray) || !itemsArray) return;

        for (int32_t i = 0; i < size; ++i) {
            uintptr_t player = 0;
            uintptr_t elemAddr = itemsArray + EspOffsets::Il2CppArray_FirstElement + static_cast<uintptr_t>(i) * sizeof(uintptr_t);
            if (SafeRead(elemAddr, player) && player) {
                outPlayers.push_back(player);
            }
        }
    }

    EspBox ComputeBox(uintptr_t camera, uintptr_t player, const EspVec3& camPos, float screenW, float screenH) const {
        EspBox box{};
        if (!baseAddr || !camera || !player || !fnGetPosInjected) return box;

        auto getBiped = reinterpret_cast<GetBipedFn>(baseAddr + EspOffsets::RVA_Player_GetBipedMap);
        if (!getBiped) return box;

        uintptr_t biped = getBiped(player);
        if (!biped) return box;

        uintptr_t headTr = 0, lFootTr = 0, rFootTr = 0;
        SafeRead(biped + EspOffsets::Biped_Head, headTr);
        SafeRead(biped + EspOffsets::Biped_LeftFoot, lFootTr);
        SafeRead(biped + EspOffsets::Biped_RightFoot, rFootTr);

        EspVec3 headPos{}, lf{}, rf{};
        if (!GetTransformPos(headTr, headPos)) return box;

        EspVec3 footPos = headPos;
        footPos.y -= 1.6f;
        bool okL = GetTransformPos(lFootTr, lf);
        bool okR = GetTransformPos(rFootTr, rf);
        if (okL && okR) {
            footPos.x = (lf.x + rf.x) * 0.5f;
            footPos.y = (lf.y < rf.y) ? lf.y : rf.y;
            footPos.z = (lf.z + rf.z) * 0.5f;
        } else if (okL) {
            footPos = lf;
        } else if (okR) {
            footPos = rf;
        }

        EspVec3 topWorld{ headPos.x, headPos.y + 0.22f, headPos.z };
        EspVec3 botWorld{ footPos.x, footPos.y - 0.08f, footPos.z };

        EspVec2 top2D{}, bot2D{}, head2D{};
        if (!WorldToScreen(camera, topWorld, screenW, screenH, top2D)) return box;
        if (!WorldToScreen(camera, botWorld, screenW, screenH, bot2D)) return box;
        if (!WorldToScreen(camera, headPos, screenW, screenH, head2D)) head2D = top2D;

        float h = std::fabs(bot2D.y - top2D.y);
        if (h < 3.f || h > screenH * 1.5f) return box;

        float w = h * 0.48f;
        float cx = (top2D.x + bot2D.x) * 0.5f;

        float dx = headPos.x - camPos.x;
        float dy = headPos.y - camPos.y;
        float dz = headPos.z - camPos.z;

        box.valid = true;
        box.left = cx - w * 0.5f;
        box.right = cx + w * 0.5f;
        box.top = (top2D.y < bot2D.y) ? top2D.y : bot2D.y;
        box.bottom = (top2D.y > bot2D.y) ? top2D.y : bot2D.y;
        box.head2D = head2D;
        box.foot2D = bot2D;
        box.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        box.playerPtr = player;
        return box;
    }

    void DrawEspOverlay(bool enableEsp = true, bool showDebugInfo = true) {
        ImGuiIO& io = ImGui::GetIO();
        float w = io.DisplaySize.x;
        float h = io.DisplaySize.y;
        if (w <= 1.f || h <= 1.f) return;

        uintptr_t cam = GetMainCamera();
        EspVec3 camPos{};
        bool hasCamPos = false;
        if (cam && fnGetPosInjected) {
            uintptr_t camTr = 0;
            if (SafeRead(cam + 0x10, camTr) && camTr) {
                hasCamPos = GetTransformPos(camTr, camPos);
            }
        }

        std::vector<uintptr_t> players;
        CollectPlayers(players);

        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        int drawnCount = 0;

        if (enableEsp && cam) {
            for (uintptr_t p : players) {
                EspBox box = ComputeBox(cam, p, camPos, w, h);
                if (!box.valid) continue;

                draw->AddRect(
                    ImVec2(box.left, box.top),
                    ImVec2(box.right, box.bottom),
                    IM_COL32(255, 50, 50, 255),
                    0.f, 0, 2.f
                );

                if (hasCamPos) {
                    char distBuf[32];
                    std::snprintf(distBuf, sizeof(distBuf), "%.0fm", box.distance);
                    draw->AddText(ImVec2(box.left, box.top - 16.f), IM_COL32(255, 255, 255, 255), distBuf);
                }
                ++drawnCount;
            }
        }

        if (showDebugInfo) {
            ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_Once);
            ImGui::Begin("ESP Debug", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
            ImGui::Text("Base: 0x%llX", static_cast<unsigned long long>(baseAddr));
            ImGui::Text("Camera: 0x%llX", static_cast<unsigned long long>(cam));
            ImGui::Text("Players in list: %zu | Drawn: %d", players.size(), drawnCount);
            ImGui::Text("ListPtr: 0x%llX", static_cast<unsigned long long>(playerListPtr));
            ImGui::End();
        }
    }
};
