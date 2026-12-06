#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <objc/runtime.h>
#include <dlfcn.h>
#include "imgui.h"
#include "imgui_impl_metal.h"
#include "cheat_logic.h"
#include "EspCalc.h"

static bool g_ImGuiInitialized = false;
static bool g_EspInitialized = false;
static EspEngine g_EspEngine;
static void (*orig_presentDrawable)(id self, SEL _cmd, id<MTLDrawable> drawable) = nullptr;

extern Matrix4x4 GetCurrentViewProj(uintptr_t moduleBase);
extern uintptr_t GetUnityFrameworkBase();

static void EnsureEspReady(uintptr_t base) {
    if (!base) return;
    if (!g_EspInitialized) {
        auto resolveFn = reinterpret_cast<EspEngine::ResolveICallFn>(
            dlsym(RTLD_DEFAULT, "il2cpp_resolve_icall")
        );
        g_EspEngine.InitWithBase(base, resolveFn);
        g_EspInitialized = true;
    } else if (g_EspEngine.baseAddr != base) {
        g_EspEngine.baseAddr = base;
    }
}

static void hk_presentDrawable(id self, SEL _cmd, id<MTLDrawable> drawable) {
    id<MTLCommandBuffer> cmdBuf = (id<MTLCommandBuffer>)self;
    id<MTLDevice> device = [cmdBuf device];

    if (!g_ImGuiInitialized && device != nil) {
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        ImGui_ImplMetal_Init(device);
        g_ImGuiInitialized = true;
    }

    if (g_ImGuiInitialized && drawable != nil) {
        id<CAMetalDrawable> metalDrawable = (id<CAMetalDrawable>)drawable;
        id<MTLTexture> texture = [metalDrawable texture];

        if (texture != nil) {
            float w = static_cast<float>([texture width]);
            float h = static_cast<float>([texture height]);

            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(w, h);

            MTLRenderPassDescriptor* passDesc = [MTLRenderPassDescriptor renderPassDescriptor];
            passDesc.colorAttachments[0].texture = texture;
            passDesc.colorAttachments[0].loadAction = MTLLoadActionLoad;
            passDesc.colorAttachments[0].storeAction = MTLStoreActionStore;

            id<MTLRenderCommandEncoder> encoder = [cmdBuf renderCommandEncoderWithDescriptor:passDesc];
            if (encoder != nil) {
                ImGui_ImplMetal_NewFrame(passDesc);
                ImGui::NewFrame();

                uintptr_t base = GetUnityFrameworkBase();
                if (base) {
                    EnsureEspReady(base);
                    Matrix4x4 vp = GetCurrentViewProj(base);
                    RenderWallhack(base, w, h, vp);
                    g_EspEngine.DrawEspOverlay(true, true);
                }

                ImGui::Render();
                ImGui_ImplMetal_RenderDrawData(ImGui::GetDrawData(), cmdBuf, encoder);
                [encoder endEncoding];
            }
        }
    }

    if (orig_presentDrawable) {
        orig_presentDrawable(self, _cmd, drawable);
    }
}

void InitMetalHook() {
    Class cls = objc_getClass("MTLDebugCommandBuffer");
    if (!cls) {
        cls = objc_getClass("_MTLCommandBuffer");
    }
    if (!cls) return;

    Method m = class_getInstanceMethod(cls, @selector(presentDrawable:));
    if (m) {
        orig_presentDrawable = (void (*)(id, SEL, id<MTLDrawable>))method_getImplementation(m);
        method_setImplementation(m, (IMP)hk_presentDrawable);
    }
}
