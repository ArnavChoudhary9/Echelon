// Reading and writing .ehinput files; see InputActions.hpp.
#include "Echelon/Platform/InputActions.hpp"

#include "Core/FileUtils.hpp"
#include "Project/Project.hpp"

#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <unordered_set>

namespace Echelon {

    namespace {
        constexpr const char* kTypes[]      = { "Button", "Axis1", "Axis2" };
        constexpr const char* kTriggers[]   = { "Press", "Hold", "DoubleTap" };
        constexpr const char* kDirections[] = { "", "Positive", "Negative", "Up", "Down", "Left", "Right" };

        // A hand-written file is far below these; YAML aliases can multiply a small one into millions.
        constexpr size_t kMaxActions     = 256;
        constexpr size_t kMaxBindings    = 64;     // for one action
        constexpr float  kMaxSensitivity = 1e6f;   // far more overflows to inf, and opposite bindings to NaN

        [[noreturn]] void Fail(const YAML::Node& node, const std::string& message) {
            throw YAML::RepresentationException(node.Mark(), message);
        }

        template<typename E, size_t N>
        E Name(const YAML::Node& node, const char* const (&names)[N], const char* what) {
            const std::string text = node && node.IsScalar() ? node.Scalar() : "";
            for (size_t i = 0; i < N; ++i)
                if (!text.empty() && text == names[i]) return static_cast<E>(i);
            Fail(node, std::string("unknown ") + what + " '" + text + "'");
        }

        float Number(const YAML::Node& node, const char* key) {
            const float value = node.as<float>();
            if (!std::isfinite(value)) Fail(node, std::string(key) + " must be a number");
            return value;
        }

        InputBinding ReadBinding(const YAML::Node& node, ActionType action) {
            if (!node.IsMap()) Fail(node, "a binding is { Input: <name>, ... }");
            InputBinding binding;
            const std::string name = node["Input"] ? node["Input"].as<std::string>() : "";
            const auto& inputs = NamedInputs();
            const auto found = std::find_if(inputs.begin(), inputs.end(),
                                            [&](const NamedInput& input) { return input.Name == name; });
            if (found == inputs.end()) Fail(node, "unknown input '" + name + "'");
            binding.Input = found->Source;

            if (node["As"]) binding.As = Name<InputDirection>(node["As"], kDirections, "direction");
            const bool none = binding.As == InputDirection::None;
            const bool oneWay = binding.As == InputDirection::Positive || binding.As == InputDirection::Negative;
            const InputSource input = binding.Input;
            if (action == ActionType::Button) {
                if (input.Type == InputSource::MouseMove || input.Type == InputSource::Wheel)
                    Fail(node, "'" + name + "' can't be bound to a button");
                if (!none && !(input.Type == InputSource::PadAxis && oneWay))
                    Fail(node, "As does not apply to '" + name + "' on a button");
            } else if (action == ActionType::Axis1) {
                if (input.Is2D()) Fail(node, "'" + name + "' has two axes; the action has one");
                if (!none && !oneWay) Fail(node, "a one-dimensional axis takes As: Positive or Negative");
            } else {
                if (input.Is2D() && !none) Fail(node, "As does not apply to '" + name + "'");
                if (!input.Is2D() && (none || oneWay)) Fail(node, "'" + name + "' needs As: Up, Down, Left or Right");
            }

            if (const auto value = node["DeadZone"]) binding.DeadZone = Number(value, "DeadZone");
            if (binding.DeadZone < 0.0f || binding.DeadZone >= 1.0f) Fail(node, "DeadZone must be 0 or more and below 1");
            if (const auto value = node["Sensitivity"]) binding.Sensitivity = Number(value, "Sensitivity");
            if (std::abs(binding.Sensitivity) > kMaxSensitivity) Fail(node, "Sensitivity is at most 1000000, either way");
            if (const auto value = node["Invert"]) binding.Invert = value.as<bool>();
            // A trigger only goes up from 0: turned round, it could never press a button.
            const bool trigger = input.Type == InputSource::PadAxis &&
                                 (input.Code == Gamepad::LeftTrigger || input.Code == Gamepad::RightTrigger);
            if (action == ActionType::Button && trigger && (!none || binding.Invert))
                Fail(node, "As and Invert do not apply to '" + name + "' on a button");
            if (const auto value = node["Trigger"]) binding.Trigger = Name<InputTrigger>(value, kTriggers, "trigger");
            if (binding.Trigger != InputTrigger::Press) {
                if (action != ActionType::Button) Fail(node, "Hold and DoubleTap are for Button actions");
                binding.Time = node["Time"] ? Number(node["Time"], "Time") : InputBinding::DefaultTime(binding.Trigger);
                if (!(binding.Time > 0.0f)) Fail(node, "Time must be above 0");
            }
            return binding;
        }

        /** @brief Throws what yaml-cpp throws. */
        std::vector<InputAction> Parse(const YAML::Node& root) {
            if (!root.IsMap() || !root["Actions"] || !root["Actions"].IsSequence()) Fail(root, "there is no 'Actions' list");
            if (root["Actions"].size() > kMaxActions) Fail(root["Actions"], "there are more than 256 actions");
            std::vector<InputAction> actions;
            std::unordered_set<std::string> names;
            for (const auto& node : root["Actions"]) {
                if (!node.IsMap()) Fail(node, "an action is a Name, a Type and Bindings");
                InputAction action;
                action.Name = node["Name"] && !node["Name"].IsNull() ? node["Name"].as<std::string>() : "";
                if (action.Name.empty()) Fail(node, "an action has no Name");
                if (!names.insert(action.Name).second) Fail(node, "two actions are named '" + action.Name + "'");
                action.Type = Name<ActionType>(node["Type"] ? node["Type"] : node, kTypes, "action type");
                if (const auto bindings = node["Bindings"]; bindings && !bindings.IsNull()) {
                    if (!bindings.IsSequence()) Fail(bindings, "Bindings is a list");
                    if (bindings.size() > kMaxBindings) Fail(bindings, "an action has more than 64 bindings");
                    for (const auto& binding : bindings)
                        action.Bindings.push_back(ReadBinding(binding, action.Type));
                }
                actions.push_back(std::move(action));
            }
            return actions;
        }

        std::string Emit(const std::vector<InputAction>& actions) {
            YAML::Emitter out;
            out.SetFloatPrecision(7);   // 0.15, not 0.150000006
            out << YAML::BeginMap;
            out << YAML::Key << "Version" << YAML::Value << kFileVersion;
            out << YAML::Key << "Actions" << YAML::Value << YAML::BeginSeq;
            for (const InputAction& action : actions) {
                out << YAML::BeginMap;
                out << YAML::Key << "Name" << YAML::Value << action.Name;
                out << YAML::Key << "Type" << YAML::Value << kTypes[static_cast<int>(action.Type)];
                out << YAML::Key << "Bindings" << YAML::Value << YAML::BeginSeq;
                const InputBinding plain;
                for (const InputBinding& binding : action.Bindings) {
                    out << YAML::Flow << YAML::BeginMap;
                    for (const NamedInput& input : NamedInputs())
                        if (input.Source == binding.Input) out << YAML::Key << "Input" << YAML::Value << input.Name;
                    if (binding.As != plain.As)
                        out << YAML::Key << "As" << YAML::Value << kDirections[static_cast<int>(binding.As)];
                    if (binding.DeadZone != plain.DeadZone) out << YAML::Key << "DeadZone" << YAML::Value << binding.DeadZone;
                    if (binding.Sensitivity != plain.Sensitivity)
                        out << YAML::Key << "Sensitivity" << YAML::Value << binding.Sensitivity;
                    if (binding.Invert) out << YAML::Key << "Invert" << YAML::Value << true;
                    if (binding.Trigger != plain.Trigger) {
                        out << YAML::Key << "Trigger" << YAML::Value << kTriggers[static_cast<int>(binding.Trigger)];
                        out << YAML::Key << "Time" << YAML::Value
                            << (binding.Time > 0.0f ? binding.Time : InputBinding::DefaultTime(binding.Trigger));
                    }
                    out << YAML::EndMap;
                }
                out << YAML::EndSeq << YAML::EndMap;
            }
            out << YAML::EndSeq << YAML::EndMap;
            return std::string(out.c_str()) + "\n";
        }
    }

    std::vector<InputAction> DefaultInputActions() {
        const auto input = [](const char* name, InputDirection as = InputDirection::None) {
            InputBinding binding;
            for (const NamedInput& named : NamedInputs())
                if (named.Name == name) binding.Input = named.Source;
            binding.As = as;
            return binding;
        };
        InputBinding mouse = input("Mouse");
        mouse.Sensitivity = 0.002f;   // pixels per second, against a stick's 1
        return {
            { "Move", ActionType::Axis2, { input("W", InputDirection::Up), input("S", InputDirection::Down),
                                           input("A", InputDirection::Left), input("D", InputDirection::Right),
                                           input("GamepadLeftStick") } },
            { "Look", ActionType::Axis2, { mouse, input("GamepadRightStick") } },
            { "Jump", ActionType::Button, { input("Space"), input("GamepadA") } },
            { "Fire", ActionType::Button, { input("MouseLeft"), input("GamepadRightTrigger") } },
        };
    }

    bool ReadInputFile(const fs::path& path, std::vector<InputAction>& actions, std::string& error) {
        try {
            const YAML::Node root = YAML::LoadFile(path.string());
            actions = Parse(root);
            WarnIfNewer(root, path);
            return true;
        } catch (const std::exception& e) {
            error = e.what();
            return false;
        }
    }

    bool WriteInputFile(const fs::path& path, const std::vector<InputAction>& actions, std::string& error) {
        // Only for a file of the open project: Project::Create writes a new one while another is open.
        const auto project = Project::GetActive();
        if (project && IsInside(path.lexically_normal(), project->GetRootDirectory().lexically_normal()) &&
            !project->UnconfirmedTarget(path).empty()) {
            error = "a link leads outside the project";
            return false;
        }
        std::error_code ec;
        std::vector<InputAction> old;
        if (fs::exists(path, ec) && !ReadInputFile(path, old, error)) return false;

        const std::string text = Emit(actions);
        try {
            Parse(YAML::Load(text));   // never write what could not be read back
        } catch (const std::exception& e) {
            error = e.what();
            return false;
        }
        if (!BackupIfNewer(path) || !WriteFileAtomic(path, text)) {
            error = "the file could not be written";
            return false;
        }
        return true;
    }

} // namespace Echelon
