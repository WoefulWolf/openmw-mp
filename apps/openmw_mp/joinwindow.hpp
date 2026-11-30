#ifndef OPENMW_MP_JOINWINDOW_H
#define OPENMW_MP_JOINWINDOW_H

#include <functional>
#include <string>
#include <vector>

#include "../openmw/mwgui/windowbase.hpp"

namespace MyGUI
{
    class Button;
    class EditBox;
    class ListBox;
    class TextBox;
}

namespace OMWMp
{
    /// The main menu's Multiplayer window: a server and account, then one of the account's characters
    class JoinWindow final : public MWGui::WindowModal
    {
    public:
        struct Callbacks
        {
            std::function<void(const std::string& server, const std::string& account, const std::string& password)>
                mConnect;
            std::function<void(const std::string& character)> mPlay;
            std::function<void(const std::string& character)> mDelete;
            std::function<void()> mCancel; // closed or back: drop any connection
        };

        JoinWindow(Callbacks callbacks, const std::string& server, const std::string& account);

        void onOpen() override;
        bool exit() override;

        void showLogin(const std::string& status);
        void showCharacters(const std::string& account, const std::vector<std::string>& characters,
            const std::string& status);
        /// While the server is asked; buttons wait
        void setBusy(const std::string& status);

    private:
        void onConnect(MyGUI::Widget* sender);
        void onCancel(MyGUI::Widget* sender);
        void onPlay(MyGUI::Widget* sender);
        void onDelete(MyGUI::Widget* sender);
        void onDeleteConfirmed();
        void onBack(MyGUI::Widget* sender);
        void onLoginAccept(MyGUI::EditBox* sender);
        void onNameAccept(MyGUI::EditBox* sender);
        void onCharacterSelected(MyGUI::ListBox* sender, size_t index);
        void onCharacterActivated(MyGUI::ListBox* sender, size_t index);
        void onNameChanged(MyGUI::EditBox* sender);
        std::string chosen() const; // the typed new name, else the selected character
        void enableButtons(bool enabled);

        Callbacks mCallbacks;
        bool mBusy = false;
        std::string mDeleting; // asked to confirm
        MyGUI::Widget* mLoginPanel;
        MyGUI::Widget* mCharacterPanel;
        MyGUI::EditBox* mServerEdit;
        MyGUI::EditBox* mAccountEdit;
        MyGUI::EditBox* mPasswordEdit;
        MyGUI::EditBox* mLoginStatus;
        MyGUI::Button* mConnectButton;
        MyGUI::Button* mCancelButton;
        MyGUI::TextBox* mCharactersTitle;
        MyGUI::ListBox* mCharacterList;
        MyGUI::EditBox* mNameEdit;
        MyGUI::EditBox* mCharacterStatus;
        MyGUI::Button* mDeleteButton;
        MyGUI::Button* mBackButton;
        MyGUI::Button* mPlayButton;
    };
}

#endif
