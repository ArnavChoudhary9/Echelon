#pragma once

#include "Echelon/Platform/Window.hpp"

#include <string>

/** @brief Just enough of a window for Renderer::Init(). */
class FakeWindow : public Echelon::Window {
public:
    void               PollEvents() override {}
    void               SwapBuffers() override {}
    uint32_t           GetWidth() const override { return 64; }
    uint32_t           GetHeight() const override { return 64; }
    const std::string& GetTitle() const override { return m_Title; }
    bool               ShouldClose() const override { return false; }
    void               SetShouldClose(bool) override {}
    void*              GetNativeHandle() const override { return nullptr; }
    void               SetVSync(bool) override {}
    bool               IsVSync() const override { return false; }
    double             GetTime() const override { return 0.0; }
    void               SetEventCallback(const Echelon::EventCallbackFn&) override {}
private:
    std::string m_Title;
};
