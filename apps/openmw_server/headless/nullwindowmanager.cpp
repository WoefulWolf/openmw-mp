#include "nullwindowmanager.hpp"

#include <components/debug/debuglog.hpp>
#include <components/esm/refid.hpp>

#include "../../openmw/mwgui/layout.hpp"
#include "../../openmw/mwgui/mode.hpp"
#include "../../openmw/mwworld/cellref.hpp"
#include "../../openmw/mwgui/textcolours.hpp"
#include "../../openmw/mwworld/esmstore.hpp"
#include "../../openmw/mwworld/ptr.hpp"

namespace OMWServer
{
    namespace
    {
        const MWWorld::Ptr sNoPtr;
        const ESM::RefId sNoSpell;
        const MWGui::TextColours sTextColours{};
    }

    NullWindowManager::NullWindowManager(const Translation::Storage& translations, std::string versionDescription)
        : mTranslations(translations)
        , mVersionDescription(std::move(versionDescription))
    {
    }

    void NullWindowManager::setConsoleSelectedObject(const MWWorld::Ptr&) {}

    MWWorld::Ptr NullWindowManager::getConsoleSelectedObject() const
    {
        return {};
    }

    void NullWindowManager::printToConsole(const std::string& msg, std::string_view)
    {
        Log(Debug::Info) << "console: " << msg;
    }

    const ESM::RefId& NullWindowManager::getSelectedSpell()
    {
        return sNoSpell;
    }

    const MWWorld::Ptr& NullWindowManager::getSelectedEnchantItem() const
    {
        return sNoPtr;
    }

    const MWWorld::Ptr& NullWindowManager::getSelectedWeapon() const
    {
        return sNoPtr;
    }

    void NullWindowManager::showSoulgemDialog(MWWorld::Ptr) {}

    void NullWindowManager::removeDialog(std::unique_ptr<MWGui::Layout>&&) {}

    void NullWindowManager::messageBox(std::string_view message, MWGui::ShowInDialogueMode)
    {
        Log(Debug::Info) << "message: " << message;
        if (sMessageSink)
            sMessageSink->emplace_back(message);
    }

    void NullWindowManager::scheduleMessageBox(std::string message, MWGui::ShowInDialogueMode)
    {
        Log(Debug::Info) << "message: " << message;
        if (sMessageSink)
            sMessageSink->push_back(message);
    }

    void NullWindowManager::staticMessageBox(std::string_view message)
    {
        Log(Debug::Info) << "message: " << message;
    }

    void NullWindowManager::pushGuiMode(MWGui::GuiMode mode)
    {
        // The character creation menus its scripts open; the name was given at login
        if (sChoices == nullptr)
            return;
        if (mode == MWGui::GM_Race || mode == MWGui::GM_Class || mode == MWGui::GM_Birth || mode == MWGui::GM_Review)
        {
            sChoices->mMenus.push_back(static_cast<std::uint8_t>(mode));
            sChoices->mMenuOpen = true;
        }
    }

    void NullWindowManager::disallowAll()
    {
        if (sChoices != nullptr && sChoices->mAllowedWindows != MWGui::GW_None)
        {
            sChoices->mAllowedWindows = MWGui::GW_None;
            sChoices->mControlsChanged = true;
        }
    }

    void NullWindowManager::allow(MWGui::GuiWindow window)
    {
        if (sChoices != nullptr && (sChoices->mAllowedWindows | window) != sChoices->mAllowedWindows)
        {
            sChoices->mAllowedWindows |= window;
            sChoices->mControlsChanged = true;
        }
    }

    void NullWindowManager::pushGuiMode(MWGui::GuiMode mode, const MWWorld::Ptr& arg)
    {
        // For the character whose story runs the bed's script
        if (mode == MWGui::GM_Rest && sChoices)
        {
            sChoices->mRestMenu = true;
            sChoices->mRestBed = arg.isEmpty() ? ESM::RefNum() : arg.getCellRef().getRefNum();
        }
    }

    void NullWindowManager::interactiveMessageBox(
        std::string_view message, const std::vector<std::string>& buttons, bool, int)
    {
        // For the character whose story runs it; a later one replaces it, as in vanilla
        Log(Debug::Info) << "message: " << message << " (" << buttons.size() << " buttons)";
        if (sChoices && !buttons.empty())
        {
            sChoices->mAsked = std::make_pair(std::string(message), buttons);
            sChoices->mButtons = buttons.size();
        }
        else if (sMessageSink)
            sMessageSink->emplace_back(message);
    }

    std::string_view NullWindowManager::getGameSettingString(std::string_view id, std::string_view defaultValue)
    {
        if (mStore == nullptr)
            return defaultValue;
        const ESM::GameSetting* setting = mStore->get<ESM::GameSetting>().search(id);
        if (setting && setting->mValue.getType() == ESM::VT_String)
            return setting->mValue.getString();
        return defaultValue;
    }

    const MWGui::TextColours& NullWindowManager::getTextColours()
    {
        return sTextColours;
    }

    MWWorld::Ptr NullWindowManager::getWatchedActor() const
    {
        return {};
    }
}
