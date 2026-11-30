#ifndef OPENMW_SERVER_HEADLESS_NULLINPUTMANAGER_H
#define OPENMW_SERVER_HEADLESS_NULLINPUTMANAGER_H

#include "../../openmw/mwbase/inputmanager.hpp"

#include "nullwindowmanager.hpp"

namespace OMWServer
{
    /// No local input. Control switches are the character's whose scripts run, sent to its client.
    class NullInputManager final : public MWBase::InputManager
    {
    public:
        void clear() override {}
        void update(float, bool, bool) override {}
        void changeInputMode(bool) override {}
        void setCursorMode(MWBase::CursorMode mode) override { mCursorMode = mode; }
        MWBase::CursorMode getCursorMode() const override { return mCursorMode; }
        void setCursorPosition(const osg::Vec2f&) override {}
        osg::Vec2f getCursorPosition() const override { return {}; }
        void processChangedSettings(const std::set<std::pair<std::string, std::string>>&) override {}
        void setDragDrop(bool) override {}
        bool isGamepadGuiCursorEnabled() override { return false; }
        void setGamepadGuiCursorEnabled(bool) override {}
        void toggleControlSwitch(std::string_view name, bool enabled) override
        {
            NullWindowManager::Choices* choices = NullWindowManager::choices();
            if (choices == nullptr)
                return;
            auto [it, added] = choices->mSwitches.try_emplace(std::string(name), enabled);
            if (added || it->second != enabled)
            {
                it->second = enabled;
                choices->mControlsChanged = true;
            }
        }
        bool getControlSwitch(std::string_view name) override
        {
            const NullWindowManager::Choices* choices = NullWindowManager::choices();
            if (choices == nullptr)
                return true;
            const auto it = choices->mSwitches.find(std::string(name));
            return it == choices->mSwitches.end() || it->second;
        }
        std::string_view getActionDescription(int) const override { return {}; }
        std::string getActionKeyBindingName(int) const override { return {}; }
        std::string getActionControllerBindingName(int) const override { return {}; }
        bool actionIsActive(int) const override { return false; }
        float getActionValue(int) const override { return 0.f; }
        bool isControllerButtonPressed(SDL_GameControllerButton) const override { return false; }
        float getControllerAxisValue(SDL_GameControllerAxis) const override { return 0.f; }
        int getMouseMoveX() const override { return 0; }
        int getMouseMoveY() const override { return 0; }
        void warpMouseToWidget(MyGUI::Widget*) override {}
        const std::initializer_list<int>& getActionKeySorting() override { return sNoActions; }
        const std::initializer_list<int>& getActionControllerSorting() override { return sNoActions; }
        int getNumActions() override { return 0; }
        void enableDetectingBindingMode(int, bool) override {}
        void resetToDefaultKeyBindings() override {}
        void resetToDefaultControllerBindings() override {}
        bool joystickLastUsed() override { return false; }
        void setJoystickLastUsed(bool) override {}
        std::string getControllerButtonIcon(int) override { return {}; }
        std::string getControllerAxisIcon(int) override { return {}; }
        size_t countSavedGameRecords() const override { return 0; }
        void write(ESM::ESMWriter&, Loading::Listener&) override {}
        void readRecord(ESM::ESMReader&, uint32_t) override {}
        void resetIdleTime() override {}
        bool isIdle() const override { return false; }
        void executeAction(int) override {}
        bool controlsDisabled() override { return false; }
        void saveBindings() override {}

    private:
        static inline const std::initializer_list<int> sNoActions{};
        MWBase::CursorMode mCursorMode = MWBase::CursorMode::Free;
    };
}

#endif
