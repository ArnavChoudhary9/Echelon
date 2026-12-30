#pragma once

#include "Echelon/Events/Event.hpp"

namespace Echelon {
    /**
     * @brief Represents a layer in the application. Extend this class to create custom layers.
     * 
     */
    class Layer {
    public:
        virtual ~Layer() = default;

        /**
         * @brief Called when the layer is attached to the application.
         * 
         */
        virtual void OnAttach() = 0;

        /**
         * @brief Called when the layer is detached from the application.
         * 
         */
        virtual void OnDetach() = 0;

        /**
         * @brief Called every frame to update the layer.
         * 
         * @param deltaTime The time elapsed since the last frame.
         */
        virtual void OnUpdate(float) = 0;

        /**
         * @brief Called when an event is dispatched to the layer.
         * 
         * @param event The event to handle.
         */
        virtual void OnEvent(Event& event) = 0;

        /** @brief The main loop threw: save what would be lost. The frame may be half done; draw nothing. */
        virtual void OnCrash() {}
    };
}
