#pragma once

/**
 * @file RunnerLayer.hpp
 * @brief Plays the project's start scene into the window.
 */

#include "Echelon/Echelon.hpp"

#include <vector>

class RunnerLayer : public Echelon::Layer {
public:
    explicit RunnerLayer(const Echelon::Logger& log) : m_Log(log) {}

    void OnAttach() override {
        m_Scene   = Echelon::Application::Get().GetProject()->GetCurrentScene();
        m_LogSeen = Echelon::LogBuffer::Get().LatestSeq();   // before Start: constructors can log
        m_Runtime.SetSwitchOffFailed(true);
        m_Runtime.SetInputEnabled(true);
        m_Runtime.Start(m_Scene);   // changed in place: nothing here ever saves it
        Echelon::RenderView view;
        if (!Echelon::GetPrimaryCameraView(*m_Scene, view))
            m_Log.Warn("The start scene has no Primary camera: nothing is drawn.");
        ForwardScriptLog();
    }

    void OnDetach() override {
        m_Runtime.Stop();   // OnDestroy
        ForwardScriptLog();
    }

    void OnUpdate(float deltaTime) override {
        Echelon::Window& window = Echelon::Application::Get().GetWindow();
        const uint32_t width = window.GetWidth(), height = window.GetHeight();
        if (width != 0 && height != 0) {   // 0 while minimised
            Echelon::Renderer::Get().OnResize(width, height);
            Echelon::SetSceneViewportSize(*m_Scene, width, height);
        }

        m_Runtime.Tick(deltaTime);
        ForwardScriptLog();

        Echelon::RenderView view;
        view.ClearColor = { 0.1f, 0.1f, 0.12f, 1.0f };
        const bool hasCamera = Echelon::GetPrimaryCameraView(*m_Scene, view);
        Echelon::Renderer::Get().SetWindowOutput(hasCamera);   // else the last picture would stay
        if (hasCamera)
            Echelon::Renderer::Get().Render(m_Scene, view);
    }

    // Esc, which releases the cursor, is handled by the runtime.
    void OnEvent(Echelon::Event& event) override {
        m_Runtime.OnInputEvent(event);
        if (event.GetEventType() == Echelon::EventType::MouseButtonPressed)
            m_Runtime.CaptureCursor();
    }

    void OnCrash() override { ForwardScriptLog(); }

private:
    // Debug::Log only reaches the LogBuffer; engine errors are printed by their own logger.
    // shortcut: printed once a frame, so a line can follow an error of the same tick; a LogBuffer
    // listener would keep the order.
    void ForwardScriptLog() {
        std::vector<Echelon::LogEntry> entries;
        m_LogSeen = Echelon::LogBuffer::Get().ReadSince(m_LogSeen, entries);
        for (const Echelon::LogEntry& entry : entries) {
            if (entry.Source != "Script") continue;   // our own lines come back under another name
            const std::string where = entry.File.empty() ? "" : entry.File + ":" + std::to_string(entry.Line) + ": ";
            m_Log.Log({}, entry.Level, "[Script] " + where + entry.Message);
        }
    }

    const Echelon::Logger&       m_Log;
    Echelon::ScriptRuntime       m_Runtime;
    Echelon::Ref<Echelon::Scene> m_Scene;
    uint64_t                     m_LogSeen = 0;
};
