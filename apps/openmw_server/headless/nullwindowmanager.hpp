#ifndef OPENMW_SERVER_HEADLESS_NULLWINDOWMANAGER_H
#define OPENMW_SERVER_HEADLESS_NULLWINDOWMANAGER_H

#include "../../openmw/mwbase/windowmanager.hpp"

#include <components/esm3/refnum.hpp>
#include <components/loadinglistener/loadinglistener.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace MWWorld
{
    class ESMStore;
}

namespace OMWServer
{
    /// No GUI: keeps no windows, never enters a GUI mode, logs the messages a player would see
    class NullWindowManager final : public MWBase::WindowManager
    {
    public:
        /// Last choice asked, to send, and the pressed button, which GetButtonPressed reads once
        struct Choices
        {
            std::optional<std::pair<std::string, std::vector<std::string>>> mAsked;
            std::size_t mButtons = 0; // buttons in the last one asked
            int mPressed = -1;
            // ShowRestMenu from a bed, with the bed
            bool mRestMenu = false;
            ESM::RefNum mRestBed;
            // Character creation menus the scripts opened, to send; MenuMode holds while one is open on the client
            std::vector<std::uint8_t> mMenus;
            bool mMenuOpen = false;
            // What the scripts left the player able to do, sent when it changes
            std::uint32_t mAllowedWindows = MWGui::GW_ALL;
            std::map<std::string, bool> mSwitches;
            bool mControlsChanged = false;
        };

    private:
        static inline std::vector<std::string>* sMessageSink = nullptr;
        static inline Choices* sChoices = nullptr;

    public:
        NullWindowManager(const Translation::Storage& translations, std::string versionDescription);

        void setStore(const MWWorld::ESMStore& store) { mStore = &store; }

        /// Collects a character's message boxes for the server to send. Null to stop.
        static void setMessageSink(std::vector<std::string>* sink) { sMessageSink = sink; }
        /// Script choices go to this character and GetButtonPressed reads its answer. Null to stop.
        static void setChoices(Choices* choices) { sChoices = choices; }
        static Choices* choices() { return sChoices; }

        void playVideo(std::string_view, bool, bool) override {}
        void setNewGame(bool) override {}
        void pushGuiMode(MWGui::GuiMode mode, const MWWorld::Ptr& arg) override;
        void pushGuiMode(MWGui::GuiMode mode) override;
        void popGuiMode(bool) override {}
        void removeGuiMode(MWGui::GuiMode) override {}
        void goToJail(int) override {}
        void updatePlayer() override {}
        MWGui::GuiMode getMode() const override { return MWGui::GM_None; }
        bool containsMode(MWGui::GuiMode) const override { return false; }
        bool isGuiMode() const override { return sChoices != nullptr && sChoices->mMenuOpen; }
        bool isConsoleMode() const override { return false; }
        bool isPostProcessorHudVisible() const override { return false; }
        bool isSettingsWindowVisible() const override { return false; }
        bool isInteractiveMessageBoxActive() const override { return false; }
        void toggleVisible(MWGui::GuiWindow) override {}
        void forceHide(MWGui::GuiWindow) override {}
        void unsetForceHide(MWGui::GuiWindow) override {}
        void disallowAll() override;
        void allow(MWGui::GuiWindow window) override;
        bool isAllowed(MWGui::GuiWindow) const override { return true; }
        MWGui::InventoryWindow* getInventoryWindow() override { return nullptr; }
        MWGui::CountDialog* getCountDialog() override { return nullptr; }
        MWGui::ConfirmationDialog* getConfirmationDialog() override { return nullptr; }
        MWGui::TradeWindow* getTradeWindow() override { return nullptr; }
        MWGui::HUD* getHud() override { return nullptr; }
        MWGui::PostProcessorHud* getPostProcessorHud() override { return nullptr; }
        std::vector<MWGui::WindowBase*> getGuiModeWindows(MWGui::GuiMode) override { return {}; }
        void useItem(const MWWorld::Ptr&, bool) override {}
        void updateSpellWindow() override {}
        void setConsoleSelectedObject(const MWWorld::Ptr& object) override;
        MWWorld::Ptr getConsoleSelectedObject() const override;
        void setConsoleMode(std::string_view mode) override { mConsoleMode = mode; }
        const std::string& getConsoleMode() override { return mConsoleMode; }
        void printToConsole(const std::string& msg, std::string_view color) override;
        void setDrowningTimeLeft(float, float) override {}
        void changeCell(const MWWorld::CellStore*) override {}
        void setFocusObject(const MWWorld::Ptr&) override {}
        void setFocusObjectScreenCoords(float, float) override {}
        void setCursorVisible(bool) override {}
        void setCursorActive(bool) override {}
        void setCursorInteractionEnabled(bool) override {}
        void getMousePosition(int& x, int& y) override { x = y = 0; }
        void getMousePosition(float& x, float& y) override { x = y = 0.f; }
        void setDragDrop(bool) override {}
        bool getWorldMouseOver() override { return false; }
        float getScalingFactor() const override { return 1.f; }
        bool toggleFogOfWar() override { return false; }
        bool toggleFullHelp() override { return false; }
        bool getFullHelp() const override { return false; }
        void setDrowningBarVisibility(bool) override {}
        void setHMSVisibility(bool) override {}
        void setMinimapVisibility(bool) override {}
        void setWeaponVisibility(bool) override {}
        void setSpellVisibility(bool) override {}
        void setSneakVisibility(bool) override {}
        void activateQuickKey(int) override {}
        void updateActivatedQuickKey() override {}
        const ESM::RefId& getSelectedSpell() override;
        void setSelectedSpell(const ESM::RefId&, int) override {}
        void setSelectedEnchantItem(const MWWorld::Ptr&) override {}
        const MWWorld::Ptr& getSelectedEnchantItem() const override;
        void setSelectedWeapon(const MWWorld::Ptr&) override {}
        const MWWorld::Ptr& getSelectedWeapon() const override;
        void unsetSelectedSpell() override {}
        void unsetSelectedWeapon() override {}
        void showCrosshair(bool) override {}
        bool setHudVisibility(bool) override { return false; }
        bool isHudVisible() const override { return false; }
        void disallowMouse() override {}
        void allowMouse() override {}
        void notifyInputActionBound() override {}
        void addVisitedLocation(const std::string&, int, int) override {}
        void removeDialog(std::unique_ptr<MWGui::Layout>&& dialog) override;
        void exitCurrentGuiMode() override {}
        void messageBox(std::string_view message, MWGui::ShowInDialogueMode) override;
        void scheduleMessageBox(std::string message, MWGui::ShowInDialogueMode) override;
        void staticMessageBox(std::string_view message) override;
        void removeStaticMessageBox() override {}
        void interactiveMessageBox(std::string_view message, const std::vector<std::string>&, bool, int) override;
        int readPressedButton() override
        {
            if (sChoices == nullptr)
                return -1;
            const int pressed = sChoices->mPressed;
            sChoices->mPressed = -1;
            return pressed;
        }
        void updateConsoleObjectPtr(const MWWorld::Ptr&, const MWWorld::Ptr&) override {}
        std::string_view getGameSettingString(std::string_view id, std::string_view defaultValue) override;
        void processChangedSettings(const std::set<std::pair<std::string, std::string>>&) override {}
        void executeInConsole(const std::filesystem::path&) override {}
        void enableRest() override {}
        bool getRestEnabled() override { return false; }
        bool getJournalAllowed() override { return false; }
        bool getPlayerSleeping() override { return false; }
        void wakeUpPlayer() override {}
        void showSoulgemDialog(MWWorld::Ptr item) override;
        void changePointer(const std::string&) override {}
        void createLuaCursor(const std::string&, const std::string&, int, int, int, int, double) override {}
        void removeLuaCursor(const std::string&) override {}
        void setLuaCursorOverride(const std::string&) override {}
        std::string getCurrentCursorName() const override { return {}; }
        void setEnemy(const MWWorld::Ptr&) override {}
        std::size_t getMessagesCount() const override { return 0; }
        const Translation::Storage& getTranslationDataStorage() const override { return mTranslations; }
        void setKeyFocusWidget(MyGUI::Widget*) override {}
        Loading::Listener* getLoadingScreen() override { return &mLoadingListener; }
        bool getCursorVisible() override { return false; }
        void clear() override {}
        void write(ESM::ESMWriter&, Loading::Listener&) override {}
        void readRecord(ESM::ESMReader&, uint32_t) override {}
        size_t countSavedGameRecords() const override { return 0; }
        bool isSavingAllowed() const override { return true; }
        void exitCurrentModal() override {}
        void addCurrentModal(MWGui::WindowModal*) override {}
        void removeCurrentModal(MWGui::WindowModal*) override {}
        void pinWindow(MWGui::GuiWindow) override {}
        void toggleMaximized(MWGui::Layout*) override {}
        void fadeScreenIn(const float, bool, float) override {}
        void fadeScreenOut(const float, bool, float) override {}
        void fadeScreenTo(const int, const float, bool, float) override {}
        void setBlindness(const int) override {}
        void activateHitOverlay(bool) override {}
        void setWerewolfOverlay(bool) override {}
        void toggleConsole() override {}
        void toggleDebugWindow() override {}
        void togglePostProcessorHud() override {}
        void toggleSettingsWindow() override {}
        void cycleSpell(bool) override {}
        void cycleWeapon(bool) override {}
        void playSound(const ESM::RefId&, float, float) override {}
        void addCell(MWWorld::CellStore*) override {}
        void removeCell(MWWorld::CellStore*) override {}
        void writeFog(MWWorld::CellStore*) override {}
        const MWGui::TextColours& getTextColours() override;
        bool injectKeyPress(MyGUI::KeyCode, unsigned int, bool) override { return false; }
        bool injectKeyRelease(MyGUI::KeyCode) override { return false; }
        void windowVisibilityChange(bool) override {}
        void windowResized(int, int) override {}
        void windowClosed() override {}
        bool isWindowVisible() const override { return true; }
        void watchActor(const MWWorld::Ptr&) override {}
        MWWorld::Ptr getWatchedActor() const override;
        const std::string& getVersionDescription() const override { return mVersionDescription; }
        void onDeleteCustomData(const MWWorld::Ptr&) override {}
        void forceLootMode(const MWWorld::Ptr&) override {}
        void asyncPrepareSaveMap() override {}
        void setCullMask(uint32_t mask) override { mCullMask = mask; }
        uint32_t getCullMask() override { return mCullMask; }
        void inventoryUpdated(const MWWorld::Ptr&) const override {}
        MWGui::WindowBase* getActiveControllerWindow() override { return nullptr; }
        int getControllerMenuHeight() override { return 0; }
        void cycleActiveControllerWindow(bool) override {}
        void setActiveControllerWindow(MWGui::GuiMode, size_t) override {}
        bool getControllerTooltipVisible() const override { return false; }
        void setControllerTooltipVisible(bool) override {}
        bool getControllerTooltipEnabled() const override { return false; }
        void setControllerTooltipEnabled(bool) override {}
        void restoreControllerTooltips() override {}
        void updateControllerButtonsOverlay() override {}
        const std::vector<MWGui::GuiMode>& getGuiModeStack() const override { return mGuiModes; }
        void setDisabledByLua(std::string_view, bool) override {}
        bool isWindowVisible(std::string_view) const override { return false; }
        std::vector<std::string_view> getAllWindowIds() const override { return {}; }
        std::vector<std::string_view> getAllowedWindowIds(MWGui::GuiMode) const override { return {}; }

    private:
        const Translation::Storage& mTranslations;
        const MWWorld::ESMStore* mStore = nullptr;
        std::string mVersionDescription;
        std::string mConsoleMode;
        std::vector<MWGui::GuiMode> mGuiModes;
        Loading::Listener mLoadingListener;
        uint32_t mCullMask = ~0u;
    };
}

#endif
